#include "Speedometer.h"
#include "Config.h"
#include "SettingsMenu.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "PerfTimer.h"

#include "game_sa/CVehicle.h"
#include "game_sa/CModelInfo.h"
#include "game_sa/CVehicleModelInfo.h"
#include "game_sa/CText.h"
#include "game_sa/CWorld.h"
#include "game_sa/CTimer.h"
#include "game_sa/CMenuManager.h"
#include "game_sa/CPlayerPed.h"
#include "plugin.h"

#include <cmath>
#include <vector>
#include <algorithm>

struct SpeedoVertex2D
{
    float x, y, z, rhw;
    DWORD color;
};
#define FVF_SPEEDO2D (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)

static const DWORD COL_BG       = D3DCOLOR_ARGB(235, 11, 11, 11);
static const DWORD COL_PANEL    = D3DCOLOR_ARGB(255, 15, 15, 18);
static const DWORD COL_LINE     = D3DCOLOR_ARGB(255, 34, 34, 42);
static const DWORD COL_LINE2    = D3DCOLOR_ARGB(255, 52, 52, 64);
static const DWORD COL_PURPLE   = D3DCOLOR_ARGB(255, 139, 92, 246);
static const DWORD COL_PURPLE_H = D3DCOLOR_ARGB(255, 167, 139, 250);
static const DWORD COL_TEXT     = D3DCOLOR_ARGB(255, 242, 242, 247);
static const DWORD COL_TEXT2    = D3DCOLOR_ARGB(255, 197, 203, 218);
static const DWORD COL_MUTED    = D3DCOLOR_ARGB(255, 139, 139, 153);
static const DWORD COL_GREEN    = D3DCOLOR_ARGB(255, 34, 197, 94);
static const DWORD COL_AMBER    = D3DCOLOR_ARGB(255, 250, 204, 21);
static const DWORD COL_RED      = D3DCOLOR_ARGB(255, 239, 68, 68);
static const DWORD COL_SEG_BG   = D3DCOLOR_ARGB(255, 19, 19, 23);
static const DWORD COL_SEG_ACT  = D3DCOLOR_ARGB(255, 27, 27, 34);

ID3DXFont* Speedometer::s_pFontSpeed = nullptr;
ID3DXFont* Speedometer::s_pFontSpeedLight = nullptr;
ID3DXFont* Speedometer::s_pFontMedium = nullptr;
ID3DXFont* Speedometer::s_pFontUnit = nullptr;
ID3DXFont* Speedometer::s_pFontGear = nullptr;
ID3DXFont* Speedometer::s_pFontSmall = nullptr;
ID3DXFont* Speedometer::s_pFontOdo = nullptr;

ID3DXFont* Speedometer::s_pFontMinNum = nullptr;
ID3DXFont* Speedometer::s_pFontMinUnit = nullptr;
ID3DXFont* Speedometer::s_pFontMinOdo = nullptr;
ID3DXFont* Speedometer::s_pFontMinTiny = nullptr;
ID3DXFont* Speedometer::s_pFontStripNum = nullptr;

ID3DXFont* Speedometer::s_pFontPlainNum = nullptr;
ID3DXFont* Speedometer::s_pFontPlainUnit = nullptr;
ID3DXFont* Speedometer::s_pFontPlainOdo = nullptr;
ID3DXFont* Speedometer::s_pFontPlainLabel = nullptr;

ID3DXFont* Speedometer::s_pFontBoldSpd = nullptr;
ID3DXFont* Speedometer::s_pFontBoldUnit = nullptr;
ID3DXFont* Speedometer::s_pFontBoldHp = nullptr;
ID3DXFont* Speedometer::s_pFontBoldOdo = nullptr;
ID3DXFont* Speedometer::s_pFontBoldKm = nullptr;

static constexpr float kDigitalBoldScale = 1.12f;

static constexpr float kMinimalSvgScale = 0.92f;
static bool s_inHudRender = false;
static bool s_showFuelForVeh = true;

static IDirect3DStateBlock9* s_pCachedStateBlock = nullptr;
static IDirect3DDevice9*     s_pCachedSbDevice   = nullptr;
static ID3DXSprite*          s_pTextSprite       = nullptr;
static IDirect3DDevice9*     s_pSpriteDevice     = nullptr;
static IDirect3DTexture9*    s_pBoldIconTex      = nullptr;
static IDirect3DDevice9*     s_pBoldIconDev      = nullptr;

struct SpeedoTexVertex2D
{
    float x, y, z, rhw;
    DWORD color;
    float u, v;
};
#define FVF_SPEEDO2D_TEX (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)

// Build a 6-slot 64x64 (384x64) 16x supersampled analytic-SDF icon atlas in D3DPOOL_MANAGED.
// Slots: 0=Wrench, 1=FuelPump, 2=Headlights, 3=Padlock, 4=Engine, 5=Warning.
static IDirect3DTexture9* EnsureBoldIconAtlas(IDirect3DDevice9* pDevice)
{
    if (!pDevice) return nullptr;
    if (s_pBoldIconTex && s_pBoldIconDev != pDevice)
    {
        s_pBoldIconTex->Release();
        s_pBoldIconTex = nullptr;
        s_pBoldIconDev = nullptr;
    }
    if (s_pBoldIconTex) return s_pBoldIconTex;

    constexpr int kTile = 64;
    constexpr int kSlots = 6;
    constexpr int kTexW = kTile * kSlots;
    constexpr int kTexH = kTile;
    constexpr float kPi = 3.14159265f;

    if (FAILED(pDevice->CreateTexture(kTexW, kTexH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s_pBoldIconTex, nullptr)) || !s_pBoldIconTex)
        return nullptr;
    s_pBoldIconDev = pDevice;

    auto sdSeg = [](float px, float py, float ax, float ay, float bx, float by) -> float {
        const float pax = px - ax, pay = py - ay;
        const float bax = bx - ax, bay = by - ay;
        const float denom = bax * bax + bay * bay;
        const float h = (denom > 1e-6f) ? std::clamp((pax * bax + pay * bay) / denom, 0.0f, 1.0f) : 0.0f;
        const float dx = pax - bax * h;
        const float dy = pay - bay * h;
        return sqrtf(dx * dx + dy * dy);
    };

    auto sdRoundRectOutline = [](float px, float py, float cx, float cy, float hw, float hh, float r) -> float {
        const float qx = fabsf(px - cx) - (hw - r);
        const float qy = fabsf(py - cy) - (hh - r);
        const float ox = (std::max)(qx, 0.0f);
        const float oy = (std::max)(qy, 0.0f);
        const float outside = sqrtf(ox * ox + oy * oy);
        const float inside = (std::min)((std::max)(qx, qy), 0.0f);
        return fabsf(outside + inside - r);
    };

    // Exact distance to circular arc centered at (cx,cy), radius r, angle [a0, a1] (a1 > a0)
    auto sdArc = [&](float px, float py, float cx, float cy, float r, float a0, float a1) -> float {
        float ang = atan2f(py - cy, px - cx);
        while (ang < a0) ang += 2.0f * kPi;
        while (ang > a0 + 2.0f * kPi) ang -= 2.0f * kPi;
        if (ang >= a0 && ang <= a1)
        {
            const float dx = px - cx, dy = py - cy;
            return fabsf(sqrtf(dx * dx + dy * dy) - r);
        }
        const float x0 = cx + cosf(a0) * r, y0 = cy + sinf(a0) * r;
        const float x1 = cx + cosf(a1) * r, y1 = cy + sinf(a1) * r;
        const float d0 = sqrtf((px - x0) * (px - x0) + (py - y0) * (py - y0));
        const float d1 = sqrtf((px - x1) * (px - x1) + (py - y1) * (py - y1));
        return (std::min)(d0, d1);
    };

    auto evalIcon = [&](int slot, float x, float y, float& outHalfStroke) -> float {
        float d = 1e6f;
        auto addSeg = [&](float ax, float ay, float bx, float by) {
            d = (std::min)(d, sdSeg(x, y, ax, ay, bx, by));
        };
        auto addPoly = [&](const float (*pts)[2], int n, bool closed) {
            const int cnt = closed ? n : (n - 1);
            for (int i = 0; i < cnt; ++i)
            {
                const int j = (i + 1) % n;
                addSeg(pts[i][0], pts[i][1], pts[j][0], pts[j][1]);
            }
        };

        if (slot == 0) // Wrench
        {
            outHalfStroke = 1.0f;
            static const float kWrench[][2] = {
                { 14.7f,  6.3f }, { 14.7f,  7.7f }, { 16.3f,  9.3f }, { 17.7f,  9.3f },
                { 21.5f,  5.5f }, { 21.8f,  8.3f }, { 20.4f, 11.4f }, { 17.4f, 13.5f },
                { 13.6f, 13.4f }, {  6.7f, 20.3f }, {  4.4f, 20.6f }, {  3.2f, 19.2f },
                {  3.7f, 17.3f }, { 10.6f, 10.4f }, { 10.4f,  7.0f }, { 12.1f,  3.9f },
                { 15.2f,  2.3f }, { 18.5f,  2.5f }
            };
            addPoly(kWrench, static_cast<int>(sizeof(kWrench) / sizeof(kWrench[0])), true);
        }
        else if (slot == 1) // Fuel Pump
        {
            outHalfStroke = 1.0f;
            d = (std::min)(d, sdRoundRectOutline(x, y, 9.0f, 12.0f, 5.0f, 9.0f, 2.0f));
            addSeg(7.0f, 7.0f, 11.0f, 7.0f);
            addSeg(14.0f, 9.0f, 16.0f, 9.0f);
            d = (std::min)(d, sdArc(x, y, 16.0f, 11.0f, 2.0f, -0.5f * kPi, 0.0f));
            addSeg(18.0f, 11.0f, 18.0f, 17.0f);
            d = (std::min)(d, sdArc(x, y, 19.5f, 17.0f, 1.5f, 0.0f, kPi));
            addSeg(21.0f, 17.0f, 21.0f, 8.0f);
            addSeg(21.0f, 8.0f, 18.0f, 5.0f);
        }
        else if (slot == 2) // Headlights
        {
            outHalfStroke = 1.05f;
            addSeg(9.0f, 5.0f, 9.0f, 19.0f);
            addSeg(9.0f, 5.0f, 11.0f, 5.0f);
            addSeg(9.0f, 19.0f, 11.0f, 19.0f);
            d = (std::min)(d, sdArc(x, y, 11.0f, 12.0f, 7.0f, -0.5f * kPi, 0.5f * kPi));
            addSeg(3.0f, 8.0f, 6.0f, 8.0f);
            addSeg(3.0f, 12.0f, 6.0f, 12.0f);
            addSeg(3.0f, 16.0f, 6.0f, 16.0f);
        }
        else if (slot == 3) // Padlock
        {
            outHalfStroke = 1.05f;
            d = (std::min)(d, sdRoundRectOutline(x, y, 12.0f, 15.5f, 7.0f, 4.5f, 2.0f));
            addSeg(8.0f, 11.0f, 8.0f, 8.0f);
            addSeg(16.0f, 11.0f, 16.0f, 8.0f);
            d = (std::min)(d, sdArc(x, y, 12.0f, 8.0f, 4.0f, kPi, 2.0f * kPi));
        }
        else if (slot == 4) // Engine (clean symmetric check-engine dashboard outline)
        {
            outHalfStroke = 0.88f;
            static const float kEngBody[][2] = {
                {  7.8f,  8.2f }, { 16.2f,  8.2f }, { 16.2f, 10.2f }, { 18.8f, 10.2f },
                { 18.8f,  8.6f }, { 21.4f,  8.6f }, { 21.4f, 18.0f }, { 18.8f, 18.0f },
                { 18.8f, 16.4f }, { 16.8f, 16.4f }, { 16.8f, 19.0f }, {  9.6f, 19.0f },
                {  7.6f, 17.0f }, {  5.6f, 17.0f }, {  5.6f, 10.2f }
            };
            addPoly(kEngBody, static_cast<int>(sizeof(kEngBody) / sizeof(kEngBody[0])), true);
            addSeg(8.6f, 5.2f, 15.4f, 5.2f);   // Top T-cap bar
            addSeg(12.0f, 5.2f, 12.0f, 8.2f);  // Top T-cap stem
            addSeg(5.6f, 13.4f, 2.6f, 13.4f);  // Left intake neck
            addSeg(2.6f, 9.6f, 2.6f, 17.0f);   // Left intake flange
        }
        else // Slot 5: Warning Triangle
        {
            outHalfStroke = 1.02f;
            addSeg(12.0f, 4.2f, 21.2f, 20.2f);
            addSeg(21.2f, 20.2f, 2.8f, 20.2f);
            addSeg(2.8f, 20.2f, 12.0f, 4.2f);
            addSeg(12.0f, 9.8f, 12.0f, 14.3f);
            const float dx = x - 12.0f, dy = y - 17.3f;
            d = (std::min)(d, sqrtf(dx * dx + dy * dy));
        }
        return d;
    };

    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(s_pBoldIconTex->LockRect(0, &lr, nullptr, 0)))
    {
        // Map 24x24 SVG box with 2-unit padding on each side (-2..26 -> 28 units across 64px)
        constexpr float kSvgMin = -2.0f;
        constexpr float kSvgSpan = 28.0f;
        constexpr float kUnitsPerPx = kSvgSpan / static_cast<float>(kTile);
        constexpr int kSS = 4; // 4x4 = 16x supersampling

        for (int slot = 0; slot < kSlots; ++slot)
        {
            for (int py = 0; py < kTile; ++py)
            {
                DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + py * lr.Pitch);
                for (int px = 0; px < kTile; ++px)
                {
                    float cov = 0.0f;
                    for (int sy = 0; sy < kSS; ++sy)
                    {
                        const float uy = kSvgMin + (static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / static_cast<float>(kSS)) * kUnitsPerPx;
                        for (int sx = 0; sx < kSS; ++sx)
                        {
                            const float ux = kSvgMin + (static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / static_cast<float>(kSS)) * kUnitsPerPx;
                            float halfSw = 1.0f;
                            const float dist = evalIcon(slot, ux, uy, halfSw);
                            const float edge = halfSw - dist;
                            const float aa = kUnitsPerPx * 0.45f;
                            const float a = std::clamp((edge + aa) / (2.0f * aa), 0.0f, 1.0f);
                            cov += a;
                        }
                    }
                    cov /= static_cast<float>(kSS * kSS);
                    const DWORD alpha = static_cast<DWORD>(std::clamp(static_cast<int>(roundf(cov * 255.0f)), 0, 255));
                    row[slot * kTile + px] = (alpha << 24) | 0x00FFFFFFu;
                }
            }
        }
        s_pBoldIconTex->UnlockRect(0);
    }

    return s_pBoldIconTex;
}

static void EnsureTextSprite(IDirect3DDevice9* pDevice)
{
    if (!pDevice) return;
    if (s_pTextSprite && s_pSpriteDevice != pDevice)
    {
        s_pTextSprite->Release();
        s_pTextSprite = nullptr;
        s_pSpriteDevice = nullptr;
    }
    if (!s_pTextSprite)
    {
        if (SUCCEEDED(D3DXCreateSprite(pDevice, &s_pTextSprite)) && s_pTextSprite)
            s_pSpriteDevice = pDevice;
    }
}

static void Restore2DStatesAfterSprite(IDirect3DDevice9* pDevice)
{
    if (!pDevice) return;
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);
    pDevice->SetTexture(0, nullptr);
}

static bool IsNonFuelVehicleModel(int modelId)
{
    switch (modelId)
    {
    // Planes
    case 460: case 476: case 511: case 512: case 513: case 519: case 520:
    case 553: case 577: case 592: case 593:
    // Helicopters (487 = Maverick, 488 = News Chopper, 497 = Police Maverick, etc.)
    case 417: case 425: case 447: case 469: case 487: case 488: case 497:
    case 548: case 563:
    // Bicycles
    case 481: case 509: case 510:
    // Boats
    case 430: case 446: case 452: case 453: case 454: case 472: case 473:
    case 484: case 493: case 595:
        return true;
    default:
        return false;
    }
}

static inline bool ShouldShowFuel()
{
    return Config::ShowFuel() && (!s_inHudRender || s_showFuelForVeh);
}

bool Speedometer::s_fontsLoaded = false;
float Speedometer::s_lastFontScale = 0.0f;
float Speedometer::s_smoothedSpeed = 0.0f;
float Speedometer::s_smoothedRpm = 0.12f;
float Speedometer::s_simulatedFuel = 84.0f;

void Speedometer::Initialize()
{
    Config::Load();
    SettingsMenu::Initialize();
    SampUtils::Initialize();

    PerfScope::LogMessage("[Speedometer] Initialized. Monitoring frame render latency (>1.5ms threshold).");
}

void Speedometer::Shutdown()
{
    SettingsMenu::Shutdown();
    if (s_pCachedStateBlock) { s_pCachedStateBlock->Release(); s_pCachedStateBlock = nullptr; s_pCachedSbDevice = nullptr; }
    if (s_pTextSprite)       { s_pTextSprite->Release();       s_pTextSprite = nullptr;       s_pSpriteDevice = nullptr; }
    if (s_pBoldIconTex)      { s_pBoldIconTex->Release();      s_pBoldIconTex = nullptr;      s_pBoldIconDev = nullptr; }
    ReleaseFonts();
}

void Speedometer::EnsureFonts(IDirect3DDevice9* pDevice)
{
    if (!pDevice) return;

    D3DVIEWPORT9 vp;
    pDevice->GetViewport(&vp);
    const float resScale = (vp.Height > 0) ? (static_cast<float>(vp.Height) / 1080.0f) : 1.0f;
    const float scale = Config::GetScale() * resScale;
    if (s_fontsLoaded && fabsf(s_lastFontScale - scale) < 0.01f)
        return;

    PerfScope perf("Speedometer::EnsureFonts", 1.5);
    ReleaseFonts();

    // Register embedded Inter font once per process
    static bool s_fontResourceAdded = false;
    if (!s_fontResourceAdded)
    {
        s_fontResourceAdded = true;
        ModuriFont::EnsureInterLoaded();
    }

    const char* fontName = "Inter";
    const int hSpeed      = static_cast<int>(roundf(48.0f * scale));
    const int hSpeedLight = static_cast<int>(roundf(58.0f * scale));

    D3DXCreateFontA(pDevice, hSpeedLight, 0, FW_EXTRALIGHT, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI Light", &s_pFontSpeedLight);
    if (!s_pFontSpeedLight)
    {
        D3DXCreateFontA(pDevice, hSpeedLight, 0, FW_LIGHT, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            "Segoe UI", &s_pFontSpeedLight);
    }
    const int hMedium = static_cast<int>(roundf(26.0f * scale));
    const int hUnit   = static_cast<int>(roundf(14.0f * scale));
    const int hGear   = static_cast<int>(roundf(18.0f * scale));
    const int hSmall  = static_cast<int>(roundf(12.0f * scale));
    const int hOdo    = static_cast<int>(roundf(13.0f * scale));

    D3DXCreateFontA(pDevice, hSpeed, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI Black", &s_pFontSpeed);
    if (!s_pFontSpeed)
    {
        D3DXCreateFontA(pDevice, hSpeed, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontName, &s_pFontSpeed);
    }

    D3DXCreateFontA(pDevice, hMedium, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        fontName, &s_pFontMedium);

    D3DXCreateFontA(pDevice, hUnit, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        fontName, &s_pFontUnit);

    D3DXCreateFontA(pDevice, hGear, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        fontName, &s_pFontGear);

    D3DXCreateFontA(pDevice, hSmall, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        fontName, &s_pFontSmall);

    D3DXCreateFontA(pDevice, hOdo, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        fontName, &s_pFontOdo);

    // Minimal Arc (Style 5) fonts: use negative lfHeight so Win32 GDI matches CSS/SVG EM font-size
    // at the exact same uniform scale S = kMinimalSvgScale * scale as all SVG coordinates.
    const float minS = kMinimalSvgScale * scale;
    const int hMinNum  = -std::max(1, static_cast<int>(roundf(58.0f * minS)));
    const int hMinUnit = -std::max(1, static_cast<int>(roundf(10.0f * minS)));
    const int hMinOdo  = -std::max(1, static_cast<int>(roundf(12.0f * minS)));
    const int hMinTiny = -std::max(1, static_cast<int>(roundf(8.0f  * minS)));
    const int hStripNum = -std::max(1, static_cast<int>(roundf(50.0f * 0.68f * scale)));

    D3DXCreateFontA(pDevice, hStripNum, 0, FW_EXTRALIGHT, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI Light", &s_pFontStripNum);
    if (!s_pFontStripNum)
    {
        D3DXCreateFontA(pDevice, hStripNum, 0, FW_LIGHT, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            "Segoe UI", &s_pFontStripNum);
    }

    D3DXCreateFontA(pDevice, hMinNum, 0, FW_EXTRALIGHT, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI Light", &s_pFontMinNum);
    if (!s_pFontMinNum)
    {
        D3DXCreateFontA(pDevice, hMinNum, 0, FW_LIGHT, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            "Segoe UI", &s_pFontMinNum);
    }

    D3DXCreateFontA(pDevice, hMinUnit, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontMinUnit);

    D3DXCreateFontA(pDevice, hMinOdo, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontMinOdo);

    D3DXCreateFontA(pDevice, hMinTiny, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontMinTiny);

    // Plain (Style 7) fonts: Segoe UI SemiBold / Bold matching the clean CSS prototype
    const int hPlainNum   = -std::max(1, static_cast<int>(roundf(58.0f * scale)));
    const int hPlainUnit  = -std::max(1, static_cast<int>(roundf(13.0f * scale)));
    const int hPlainOdo   = -std::max(1, static_cast<int>(roundf(13.0f * scale)));
    const int hPlainLabel = -std::max(1, static_cast<int>(roundf(10.0f * scale)));

    D3DXCreateFontA(pDevice, hPlainNum, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontPlainNum);
    D3DXCreateFontA(pDevice, hPlainUnit, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontPlainUnit);
    D3DXCreateFontA(pDevice, hPlainOdo, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontPlainOdo);
    D3DXCreateFontA(pDevice, hPlainLabel, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontPlainLabel);

    // Digital Bold (Style 9) fonts: Segoe UI Bold/SemiBold matching compact FPlayT-inspired layout
    const float boldS = kDigitalBoldScale * scale;
    const int hBoldSpd  = -std::max(1, static_cast<int>(roundf(62.0f * boldS)));
    const int hBoldUnit = -std::max(1, static_cast<int>(roundf(18.0f * boldS)));
    const int hBoldHp   = -std::max(1, static_cast<int>(roundf(16.5f * boldS)));
    const int hBoldOdo  = -std::max(1, static_cast<int>(roundf(15.5f * boldS)));
    const int hBoldKm   = -std::max(1, static_cast<int>(roundf(11.0f * boldS)));

    D3DXCreateFontA(pDevice, hBoldSpd, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontBoldSpd);
    D3DXCreateFontA(pDevice, hBoldUnit, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontBoldUnit);
    D3DXCreateFontA(pDevice, hBoldHp, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontBoldHp);
    D3DXCreateFontA(pDevice, hBoldOdo, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontBoldOdo);
    D3DXCreateFontA(pDevice, hBoldKm, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Segoe UI", &s_pFontBoldKm);

    EnsureTextSprite(pDevice);

    s_lastFontScale = scale;
    s_fontsLoaded = true;
}

void Speedometer::ReleaseFonts()
{
    if (s_pTextSprite)     { s_pTextSprite->Release();     s_pTextSprite = nullptr; s_pSpriteDevice = nullptr; }
    if (s_pFontSpeed)      { s_pFontSpeed->Release();      s_pFontSpeed = nullptr; }
    if (s_pFontSpeedLight) { s_pFontSpeedLight->Release(); s_pFontSpeedLight = nullptr; }
    if (s_pFontMedium) { s_pFontMedium->Release(); s_pFontMedium = nullptr; }
    if (s_pFontUnit)   { s_pFontUnit->Release();   s_pFontUnit = nullptr; }
    if (s_pFontGear)   { s_pFontGear->Release();   s_pFontGear = nullptr; }
    if (s_pFontSmall)  { s_pFontSmall->Release();  s_pFontSmall = nullptr; }
    if (s_pFontOdo)    { s_pFontOdo->Release();    s_pFontOdo = nullptr; }
    if (s_pFontMinNum)  { s_pFontMinNum->Release();  s_pFontMinNum = nullptr; }
    if (s_pFontMinUnit) { s_pFontMinUnit->Release(); s_pFontMinUnit = nullptr; }
    if (s_pFontMinOdo)  { s_pFontMinOdo->Release();  s_pFontMinOdo = nullptr; }
    if (s_pFontMinTiny) { s_pFontMinTiny->Release(); s_pFontMinTiny = nullptr; }
    if (s_pFontStripNum) { s_pFontStripNum->Release(); s_pFontStripNum = nullptr; }
    if (s_pFontPlainNum)   { s_pFontPlainNum->Release();   s_pFontPlainNum = nullptr; }
    if (s_pFontPlainUnit)  { s_pFontPlainUnit->Release();  s_pFontPlainUnit = nullptr; }
    if (s_pFontPlainOdo)   { s_pFontPlainOdo->Release();   s_pFontPlainOdo = nullptr; }
    if (s_pFontPlainLabel) { s_pFontPlainLabel->Release(); s_pFontPlainLabel = nullptr; }
    if (s_pFontBoldSpd)    { s_pFontBoldSpd->Release();    s_pFontBoldSpd = nullptr; }
    if (s_pFontBoldUnit)   { s_pFontBoldUnit->Release();   s_pFontBoldUnit = nullptr; }
    if (s_pFontBoldHp)     { s_pFontBoldHp->Release();     s_pFontBoldHp = nullptr; }
    if (s_pFontBoldOdo)    { s_pFontBoldOdo->Release();    s_pFontBoldOdo = nullptr; }
    if (s_pFontBoldKm)     { s_pFontBoldKm->Release();     s_pFontBoldKm = nullptr; }
    s_fontsLoaded = false;
}

void Speedometer::OnLostDevice()
{
    if (s_pCachedStateBlock) { s_pCachedStateBlock->Release(); s_pCachedStateBlock = nullptr; s_pCachedSbDevice = nullptr; }
    if (s_pTextSprite)       s_pTextSprite->OnLostDevice();
    if (s_pFontSpeed)      s_pFontSpeed->OnLostDevice();
    if (s_pFontSpeedLight) s_pFontSpeedLight->OnLostDevice();
    if (s_pFontMedium) s_pFontMedium->OnLostDevice();
    if (s_pFontUnit)   s_pFontUnit->OnLostDevice();
    if (s_pFontGear)   s_pFontGear->OnLostDevice();
    if (s_pFontSmall)  s_pFontSmall->OnLostDevice();
    if (s_pFontOdo)    s_pFontOdo->OnLostDevice();
    if (s_pFontMinNum)  s_pFontMinNum->OnLostDevice();
    if (s_pFontMinUnit) s_pFontMinUnit->OnLostDevice();
    if (s_pFontMinOdo)  s_pFontMinOdo->OnLostDevice();
    if (s_pFontMinTiny) s_pFontMinTiny->OnLostDevice();
    if (s_pFontStripNum) s_pFontStripNum->OnLostDevice();
    if (s_pFontPlainNum)   s_pFontPlainNum->OnLostDevice();
    if (s_pFontPlainUnit)  s_pFontPlainUnit->OnLostDevice();
    if (s_pFontPlainOdo)   s_pFontPlainOdo->OnLostDevice();
    if (s_pFontPlainLabel) s_pFontPlainLabel->OnLostDevice();
    if (s_pFontBoldSpd)    s_pFontBoldSpd->OnLostDevice();
    if (s_pFontBoldUnit)   s_pFontBoldUnit->OnLostDevice();
    if (s_pFontBoldHp)     s_pFontBoldHp->OnLostDevice();
    if (s_pFontBoldOdo)    s_pFontBoldOdo->OnLostDevice();
    if (s_pFontBoldKm)     s_pFontBoldKm->OnLostDevice();
    SettingsMenu::OnLostDevice();
}

void Speedometer::OnResetDevice()
{
    if (s_pTextSprite)     s_pTextSprite->OnResetDevice();
    if (s_pFontSpeed)      s_pFontSpeed->OnResetDevice();
    if (s_pFontSpeedLight) s_pFontSpeedLight->OnResetDevice();
    if (s_pFontMedium) s_pFontMedium->OnResetDevice();
    if (s_pFontUnit)   s_pFontUnit->OnResetDevice();
    if (s_pFontGear)   s_pFontGear->OnResetDevice();
    if (s_pFontSmall)  s_pFontSmall->OnResetDevice();
    if (s_pFontOdo)    s_pFontOdo->OnResetDevice();
    if (s_pFontMinNum)  s_pFontMinNum->OnResetDevice();
    if (s_pFontMinUnit) s_pFontMinUnit->OnResetDevice();
    if (s_pFontMinOdo)  s_pFontMinOdo->OnResetDevice();
    if (s_pFontMinTiny) s_pFontMinTiny->OnResetDevice();
    if (s_pFontStripNum) s_pFontStripNum->OnResetDevice();
    if (s_pFontPlainNum)   s_pFontPlainNum->OnResetDevice();
    if (s_pFontPlainUnit)  s_pFontPlainUnit->OnResetDevice();
    if (s_pFontPlainOdo)   s_pFontPlainOdo->OnResetDevice();
    if (s_pFontPlainLabel) s_pFontPlainLabel->OnResetDevice();
    if (s_pFontBoldSpd)    s_pFontBoldSpd->OnResetDevice();
    if (s_pFontBoldUnit)   s_pFontBoldUnit->OnResetDevice();
    if (s_pFontBoldHp)     s_pFontBoldHp->OnResetDevice();
    if (s_pFontBoldOdo)    s_pFontBoldOdo->OnResetDevice();
    if (s_pFontBoldKm)     s_pFontBoldKm->OnResetDevice();
    SettingsMenu::OnResetDevice();
}

void Speedometer::DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f) return;
    SpeedoVertex2D verts[4] = {
        { x,     y,     0.0f, 1.0f, color },
        { x + w, y,     0.0f, 1.0f, color },
        { x,     y + h, 0.0f, 1.0f, color },
        { x + w, y + h, 0.0f, 1.0f, color }
    };
    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(SpeedoVertex2D));
}

void Speedometer::DrawBorderRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
    DrawFilledRect(pDevice, x, y, w, thickness, color);
    DrawFilledRect(pDevice, x, y + h - thickness, w, thickness, color);
    DrawFilledRect(pDevice, x, y + thickness, thickness, h - (thickness * 2.0f), color);
    DrawFilledRect(pDevice, x + w - thickness, y + thickness, thickness, h - (thickness * 2.0f), color);
}

void Speedometer::DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f) return;
    if (radius <= 0.0f) { DrawFilledRect(pDevice, x, y, w, h, color); return; }

    if (radius > w * 0.5f) radius = w * 0.5f;
    if (radius > h * 0.5f) radius = h * 0.5f;

    // Center body
    DrawFilledRect(pDevice, x + radius, y, w - 2.0f * radius, h, color);
    // Left & Right body
    DrawFilledRect(pDevice, x, y + radius, radius, h - 2.0f * radius, color);
    DrawFilledRect(pDevice, x + w - radius, y + radius, radius, h - 2.0f * radius, color);

    const int arcSegs = 6;
    const float kPi = 3.14159265f;

    auto drawCorner = [&](float cx, float cy, float startAng) {
        std::vector<SpeedoVertex2D> fan(arcSegs + 2);
        fan[0] = { cx, cy, 0.0f, 1.0f, color };
        for (int i = 0; i <= arcSegs; ++i)
        {
            float theta = startAng + (static_cast<float>(i) / static_cast<float>(arcSegs)) * (kPi * 0.5f);
            fan[i + 1] = { cx + cosf(theta) * radius, cy + sinf(theta) * radius, 0.0f, 1.0f, color };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_SPEEDO2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, arcSegs, fan.data(), sizeof(SpeedoVertex2D));
    };

    drawCorner(x + radius, y + radius, kPi);                 // Top-left
    drawCorner(x + w - radius, y + radius, kPi * 1.5f);      // Top-right
    drawCorner(x + w - radius, y + h - radius, 0.0f);        // Bottom-right
    drawCorner(x + radius, y + h - radius, kPi * 0.5f);      // Bottom-left
}

void Speedometer::DrawSectorWedge(IDirect3DDevice9* pDevice, float cx, float cy, float radius, float startAngleRad, float endAngleRad, DWORD centerColor, DWORD rimColor, int segments)
{
    if (!pDevice || radius <= 0.0f || endAngleRad <= startAngleRad) return;
    if (segments < 8) segments = 8;

    std::vector<SpeedoVertex2D> fan(segments + 2);
    fan[0] = { cx, cy, 0.0f, 1.0f, centerColor };
    for (int i = 0; i <= segments; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(segments);
        float theta = startAngleRad + (endAngleRad - startAngleRad) * t;
        fan[i + 1] = { cx + cosf(theta) * radius, cy + sinf(theta) * radius, 0.0f, 1.0f, rimColor };
    }

    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segments, fan.data(), sizeof(SpeedoVertex2D));
}

void Speedometer::DrawArc(IDirect3DDevice9* pDevice, float cx, float cy, float radius, float thickness, float startAngleRad, float endAngleRad, DWORD color, int segments)
{
    if (segments < 8) segments = 8;
    if (thickness <= 0.0f || radius <= 0.0f) return;

    float rIn = radius - thickness * 0.5f;
    float rOut = radius + thickness * 0.5f;
    if (rIn < 0.0f) rIn = 0.0f;

    std::vector<SpeedoVertex2D> strip((segments + 1) * 2);
    for (int i = 0; i <= segments; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(segments);
        float angle = startAngleRad + (endAngleRad - startAngleRad) * t;
        float cosA = cosf(angle);
        float sinA = sinf(angle);

        strip[2 * i]     = { cx + cosA * rOut, cy + sinA * rOut, 0.0f, 1.0f, color };
        strip[2 * i + 1] = { cx + cosA * rIn,  cy + sinA * rIn,  0.0f, 1.0f, color };
    }

    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, segments * 2, strip.data(), sizeof(SpeedoVertex2D));
}

void Speedometer::DrawFilledCircle(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD color, int segments)
{
    if (radius <= 0.0f) return;
    if (segments < 8) segments = 8;

    const float kPi = 3.14159265f;
    std::vector<SpeedoVertex2D> fan(segments + 2);
    fan[0] = { cx, cy, 0.0f, 1.0f, color };
    for (int i = 0; i <= segments; ++i)
    {
        float theta = (static_cast<float>(i) / static_cast<float>(segments)) * (2.0f * kPi);
        fan[i + 1] = { cx + cosf(theta) * radius, cy + sinf(theta) * radius, 0.0f, 1.0f, color };
    }
    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segments, fan.data(), sizeof(SpeedoVertex2D));
}

void Speedometer::DrawRadialTick(IDirect3DDevice9* pDevice, float cx, float cy, float rInner, float rOuter, float angleRad, float thickness, DWORD color)
{
    if (rOuter <= rInner || thickness <= 0.0f) return;

    float cosA = cosf(angleRad);
    float sinA = sinf(angleRad);

    float nx = -sinA * (thickness * 0.5f);
    float ny =  cosA * (thickness * 0.5f);

    float inX = cx + cosA * rInner;
    float inY = cy + sinA * rInner;
    float outX = cx + cosA * rOuter;
    float outY = cy + sinA * rOuter;

    SpeedoVertex2D verts[4] = {
        { inX - nx,  inY - ny,  0.0f, 1.0f, color },
        { inX + nx,  inY + ny,  0.0f, 1.0f, color },
        { outX - nx, outY - ny, 0.0f, 1.0f, color },
        { outX + nx, outY + ny, 0.0f, 1.0f, color }
    };

    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(SpeedoVertex2D));
}

void Speedometer::DrawVectorHeart(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    const float kPi = 3.14159265f;
    const int segments = 16;
    SpeedoVertex2D fan[18];
    fan[0] = { cx, cy + radius * 0.15f, 0.0f, 1.0f, fillColor };

    for (int i = 0; i <= segments; ++i)
    {
        float t = static_cast<float>(i) * (2.0f * kPi / static_cast<float>(segments));
        float hx = 16.0f * powf(sinf(t), 3.0f);
        float hy = -(13.0f * cosf(t) - 5.0f * cosf(2.0f * t) - 2.0f * cosf(3.0f * t) - cosf(4.0f * t));
        float scaleH = (radius / 17.0f);
        fan[i + 1] = { cx + hx * scaleH, cy + hy * scaleH, 0.0f, 1.0f, fillColor };
    }

    pDevice->SetTexture(0, nullptr);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segments, fan, sizeof(SpeedoVertex2D));

    if ((outlineColor & 0xFF000000) != 0)
    {
        SpeedoVertex2D outline[17];
        for (int i = 0; i <= segments; ++i)
        {
            outline[i] = fan[i + 1];
            outline[i].color = outlineColor;
        }
        pDevice->DrawPrimitiveUP(D3DPT_LINESTRIP, segments, outline, sizeof(SpeedoVertex2D));
    }
}

void Speedometer::DrawVectorLightning(IDirect3DDevice9* pDevice, float cx, float cy, float w, float h, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    float hw = w * 0.5f;
    float hh = h * 0.5f;

    SpeedoVertex2D fan[8] = {
        { cx, cy, 0.0f, 1.0f, fillColor },
        { cx + hw * 0.2f,  cy - hh,        0.0f, 1.0f, fillColor },
        { cx - hw * 0.8f,  cy + hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx - hw * 0.1f,  cy + hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx - hw * 0.3f,  cy + hh,        0.0f, 1.0f, fillColor },
        { cx + hw * 0.8f,  cy - hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx + hw * 0.1f,  cy - hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx + hw * 0.2f,  cy - hh,        0.0f, 1.0f, fillColor }
    };

    pDevice->SetTexture(0, nullptr);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 6, fan, sizeof(SpeedoVertex2D));

    if ((outlineColor & 0xFF000000) != 0)
    {
        SpeedoVertex2D outline[7];
        for (int i = 0; i < 7; ++i) { outline[i] = fan[i + 1]; outline[i].color = outlineColor; }
        pDevice->DrawPrimitiveUP(D3DPT_LINESTRIP, 6, outline, sizeof(SpeedoVertex2D));
    }
}

void Speedometer::DrawVectorLock(IDirect3DDevice9* pDevice, float cx, float cy, float sz, bool locked, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    const float bodyW = sz * 0.82f;
    const float bodyH = sz * 0.54f;
    const float bodyX = cx - bodyW * 0.5f;
    const float bodyY = cy + sz * 0.50f - bodyH;
    const float radius = (std::max)(1.0f, sz * 0.14f);

    const float shackleR = bodyW * 0.28f;
    const float shackleThick = (std::max)(1.2f, sz * 0.13f);
    const float kPi = 3.14159265f;
    const float shackleTopCy = bodyY - sz * (locked ? 0.16f : 0.26f);

    if (locked)
    {
        // Closed shackle: vertical legs seated into both sides of the padlock body
        const float legH = (bodyY + sz * 0.04f) - shackleTopCy;
        DrawFilledRect(pDevice, cx - shackleR - shackleThick * 0.5f, shackleTopCy, shackleThick, legH, outlineColor);
        DrawFilledRect(pDevice, cx + shackleR - shackleThick * 0.5f, shackleTopCy, shackleThick, legH, outlineColor);
        DrawArc(pDevice, cx, shackleTopCy, shackleR, shackleThick, kPi, 2.0f * kPi, outlineColor, 16);
    }
    else
    {
        // Open shackle: left leg anchored into the body, right side clearly raised open
        const float leftLegH = (bodyY + sz * 0.04f) - shackleTopCy;
        const float rightLegH = (bodyY - sz * 0.15f) - shackleTopCy;
        DrawFilledRect(pDevice, cx - shackleR - shackleThick * 0.5f, shackleTopCy, shackleThick, leftLegH, outlineColor);
        if (rightLegH > 0.0f)
            DrawFilledRect(pDevice, cx + shackleR - shackleThick * 0.5f, shackleTopCy, shackleThick, rightLegH, outlineColor);
        DrawArc(pDevice, cx, shackleTopCy, shackleR, shackleThick, kPi, 2.0f * kPi, outlineColor, 16);
    }

    DrawRoundedRect(pDevice, bodyX, bodyY, bodyW, bodyH, radius, fillColor);
    DrawBorderRect(pDevice, bodyX, bodyY, bodyW, bodyH, (std::max)(0.8f, sz * 0.07f), outlineColor);

    // Contrasting keyhole dot + stem so it remains crisp even on light fills
    const int fR = (fillColor >> 16) & 0xFF;
    const int fG = (fillColor >> 8) & 0xFF;
    const int fB = fillColor & 0xFF;
    const int fA = (fillColor >> 24) & 0xFF;
    const bool lightFill = (fA > 140) && ((fR * 299 + fG * 587 + fB * 114) / 1000 > 150);
    const DWORD holeCol = lightFill ? D3DCOLOR_ARGB(220, 11, 11, 18) : outlineColor;
    const float holeCy = bodyY + bodyH * 0.44f;
    const float stemW = (std::max)(1.0f, sz * 0.10f);
    DrawFilledCircle(pDevice, cx, holeCy, (std::max)(1.0f, sz * 0.095f), holeCol, 10);
    DrawFilledRect(pDevice, cx - stemW * 0.5f, holeCy, stemW, bodyH * 0.30f, holeCol);
}

void Speedometer::DrawVectorFuelPump(IDirect3DDevice9* pDevice, float cx, float cy, float sz, DWORD color)
{
    if (!pDevice || sz <= 0.0f) return;
    const float bodyW = sz * 0.55f;
    const float bodyH = sz * 0.82f;
    const float bodyX = cx - sz * 0.45f;
    const float bodyY = cy - bodyH * 0.5f;

    // Pump main body
    DrawRoundedRect(pDevice, bodyX, bodyY, bodyW, bodyH, 1.5f, color);

    // Inner fuel meter readout window
    const float winW = bodyW * 0.65f;
    const float winH = bodyH * 0.28f;
    const float winX = bodyX + (bodyW - winW) * 0.5f;
    const float winY = bodyY + bodyH * 0.16f;
    DrawFilledRect(pDevice, winX, winY, winW, winH, D3DCOLOR_ARGB(255, 10, 12, 17));

    // Hose coming out of top right curving down
    const float hoseW = sz * 0.28f;
    const float hoseTopX = bodyX + bodyW;
    const float hoseTopY = bodyY + bodyH * 0.30f;
    DrawFilledRect(pDevice, hoseTopX, hoseTopY, hoseW, 1.5f, color);
    DrawFilledRect(pDevice, hoseTopX + hoseW - 1.5f, hoseTopY, 1.5f, bodyH * 0.50f, color);
    // Nozzle tip pointing inward
    DrawFilledRect(pDevice, hoseTopX + hoseW - 3.5f, hoseTopY + bodyH * 0.50f - 1.5f, 3.5f, 1.5f, color);
}

static bool ShouldShowOdometer(float distanceKm)
{
    return distanceKm >= 0.0f && Config::ShowOdometer();
}

static void FormatOdometer(float distanceKm, char* out, size_t outSize, bool useMiles)
{
    if (!out || outSize == 0) return;
    float dist = useMiles ? (distanceKm * 0.621371f) : distanceKm;
    int intDist = static_cast<int>(floorf(dist + 0.5f));
    if (intDist < 0) intDist = 0;

    const char* unit = useMiles ? "MI" : "KM";
    if (intDist >= 1000000)
    {
        sprintf_s(out, outSize, "%d,%03d,%03d %s", intDist / 1000000, (intDist / 1000) % 1000, intDist % 1000, unit);
    }
    else if (intDist >= 1000)
    {
        sprintf_s(out, outSize, "%d,%03d %s", intDist / 1000, intDist % 1000, unit);
    }
    else
    {
        sprintf_s(out, outSize, "%d %s", intDist, unit);
    }
}

static std::string GetVehicleDisplayName(CVehicle* pVeh)
{
    if (!pVeh) return "VEHICLE";
    const int modelId = pVeh->m_nModelIndex;
    if (modelId >= 400 && modelId <= 611)
    {
        CBaseModelInfo* pBase = CModelInfo::GetModelInfo(modelId);
        if (pBase && pBase->GetModelType() == MODEL_INFO_VEHICLE)
        {
            CVehicleModelInfo* pInfo = reinterpret_cast<CVehicleModelInfo*>(pBase);
            if (pInfo && pInfo->m_szGameName[0] != '\0')
            {
                const char* gxtName = TheText.Get(pInfo->m_szGameName);
                if (gxtName && gxtName[0] != '\0')
                {
                    std::string upperName = gxtName;
                    for (char& c : upperName) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
                    return upperName;
                }
            }
        }
    }
    return "VEHICLE";
}

void Speedometer::DrawHeadlightIndicator(IDirect3DDevice9* pDevice, float cx, float cy, float radius, bool lightsOn)
{
    if (!pDevice) return;
    const float kPi = 3.14159265f;
    DWORD bgCol = lightsOn ? D3DCOLOR_ARGB(255, 34, 197, 94) : D3DCOLOR_ARGB(190, 24, 24, 30);
    DWORD borderCol = lightsOn ? D3DCOLOR_ARGB(255, 0, 0, 0) : D3DCOLOR_ARGB(190, 52, 52, 64);
    DrawFilledCircle(pDevice, cx, cy, radius, bgCol, 20);
    DrawArc(pDevice, cx, cy, radius, 1.2f, 0.0f, 2.0f * kPi, borderCol, 20);

    if (lightsOn)
    {
        // 3 light beam lines projecting left
        DWORD rayCol = D3DCOLOR_ARGB(255, 255, 255, 255);
        for (int r = -1; r <= 1; ++r)
        {
            float ry = cy + r * (radius * 0.42f);
            DrawFilledRect(pDevice, cx - radius * 0.65f, ry - 0.75f, radius * 0.42f, 1.5f, rayCol);
        }
        DrawArc(pDevice, cx + radius * 0.08f, cy, radius * 0.45f, 1.5f, -0.45f * kPi, 0.45f * kPi, rayCol, 12);
    }
    else
    {
        DrawFilledCircle(pDevice, cx, cy, radius * 0.35f, D3DCOLOR_ARGB(120, 100, 100, 120), 12);
    }
}

void Speedometer::DrawEngineIndicator(IDirect3DDevice9* pDevice, float cx, float cy, float radius, bool engineOn)
{
    if (!pDevice) return;
    const float kPi = 3.14159265f;
    DWORD bgCol = engineOn ? D3DCOLOR_ARGB(255, 245, 158, 11) : D3DCOLOR_ARGB(190, 24, 24, 30);
    DWORD borderCol = engineOn ? D3DCOLOR_ARGB(255, 0, 0, 0) : D3DCOLOR_ARGB(190, 52, 52, 64);
    DrawFilledCircle(pDevice, cx, cy, radius, bgCol, 20);
    DrawArc(pDevice, cx, cy, radius, 1.2f, 0.0f, 2.0f * kPi, borderCol, 20);

    if (engineOn)
    {
        // Engine block icon in solid black
        float bw = radius * 0.95f;
        float bh = radius * 0.62f;
        DrawFilledRect(pDevice, cx - bw * 0.5f, cy - bh * 0.5f, bw, bh, D3DCOLOR_ARGB(255, 0, 0, 0));
        DrawFilledRect(pDevice, cx - bw * 0.25f, cy - bh * 0.5f - 1.5f, bw * 0.5f, 1.5f, D3DCOLOR_ARGB(255, 0, 0, 0));
    }
    else
    {
        DrawFilledCircle(pDevice, cx, cy, radius * 0.35f, D3DCOLOR_ARGB(120, 100, 100, 120), 12);
    }
}

void Speedometer::DrawTextWithOutline(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD outlineColor, DWORD format, float outlineDist)
{
    if (!pFont || !text || text[0] == '\0') return;

    const DWORD drawFormat = format | DT_NOCLIP;

    const float d = (outlineDist > 0.0f) ? outlineDist : 1.5f;
    const float offsets[8][2] = {
        { -d, 0 }, { d, 0 }, { 0, -d }, { 0, d },
        { -d, -d }, { d, -d }, { -d, d }, { d, d }
    };

    const bool useSprite = (s_pTextSprite != nullptr) &&
        SUCCEEDED(s_pTextSprite->Begin(D3DXSPRITE_ALPHABLEND | D3DXSPRITE_DONOTSAVESTATE));
    ID3DXSprite* spr = useSprite ? s_pTextSprite : nullptr;

    for (int i = 0; i < 8; ++i)
    {
        RECT rOut = {
            static_cast<LONG>(floor(x + offsets[i][0])),
            static_cast<LONG>(floor(y + offsets[i][1])),
            static_cast<LONG>(ceil(x + w + offsets[i][0])),
            static_cast<LONG>(ceil(y + h + offsets[i][1]))
        };
        pFont->DrawTextA(spr, text, -1, &rOut, drawFormat, outlineColor);
    }

    RECT r = {
        static_cast<LONG>(floor(x)),
        static_cast<LONG>(floor(y)),
        static_cast<LONG>(ceil(x + w)),
        static_cast<LONG>(ceil(y + h))
    };
    pFont->DrawTextA(spr, text, -1, &r, drawFormat, color);

    if (useSprite)
    {
        s_pTextSprite->End();
        Restore2DStatesAfterSprite(s_pSpriteDevice);
    }
}

void Speedometer::DrawTextWithShadow(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format)
{
    if (!pFont || !text || text[0] == '\0') return;

    const DWORD drawFormat = format | DT_NOCLIP;

    const bool useSprite = (s_pTextSprite != nullptr) &&
        SUCCEEDED(s_pTextSprite->Begin(D3DXSPRITE_ALPHABLEND | D3DXSPRITE_DONOTSAVESTATE));
    ID3DXSprite* spr = useSprite ? s_pTextSprite : nullptr;

    RECT rShadow = {
        static_cast<LONG>(floor(x + 1.5f)),
        static_cast<LONG>(floor(y + 1.5f)),
        static_cast<LONG>(ceil(x + w + 1.5f)),
        static_cast<LONG>(ceil(y + h + 1.5f))
    };
    pFont->DrawTextA(spr, text, -1, &rShadow, drawFormat, D3DCOLOR_ARGB(220, 0, 0, 0));

    RECT r = {
        static_cast<LONG>(floor(x)),
        static_cast<LONG>(floor(y)),
        static_cast<LONG>(ceil(x + w)),
        static_cast<LONG>(ceil(y + h))
    };
    pFont->DrawTextA(spr, text, -1, &r, drawFormat, color);

    if (useSprite)
    {
        s_pTextSprite->End();
        Restore2DStatesAfterSprite(s_pSpriteDevice);
    }
}

void Speedometer::Render()
{
    SampUtils::ProcessChatCommands();

    if (!Config::IsEnabled()) return;

    // Don't render when game is paused or menu is open
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive) return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(
        *reinterpret_cast<uintptr_t*>(0xC97C28));
    if (!pDevice) return;
    HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if ((hwnd && IsIconic(hwnd)) || pDevice->TestCooperativeLevel() != D3D_OK)
        return;

    // Ensure fonts are warmed up immediately while on foot (takes 0ms once loaded)
    EnsureFonts(pDevice);

    // Check if player is inside an active vehicle
    CVehicle* pVeh = FindPlayerVehicle(-1, false);
    if (!pVeh) return;

    PerfScope perf("Speedometer::Render", 1.5);

    // Cached D3D9 State block capture (avoid CreateStateBlock + Release every frame)
    if (s_pCachedStateBlock && s_pCachedSbDevice != pDevice)
    {
        s_pCachedStateBlock->Release();
        s_pCachedStateBlock = nullptr;
        s_pCachedSbDevice = nullptr;
    }
    if (!s_pCachedStateBlock)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pCachedStateBlock)) || !s_pCachedStateBlock)
            return;
        s_pCachedSbDevice = pDevice;
    }
    s_pCachedStateBlock->Capture();

    D3DMATRIX matWorld, matView, matProj;
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    D3DVIEWPORT9 vp;
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float resScale = (screenH > 0.0f) ? (screenH / 1080.0f) : 1.0f;
    const float scale = Config::GetScale() * resScale;

    // Reset render states
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);

    // ----------------------------------------------------
    // Vehicle Telemetry Calculations
    // ----------------------------------------------------
    // Bugged calls GetPlayerSpeed(playerid, 0), excluding vertical movement.
    const CVector& vel = pVeh->m_vecMoveSpeed;
    const float rawKmh = sqrtf(vel.x * vel.x + vel.y * vel.y) * 100.0f * 1.6f;

    static CVehicle* s_pLastSpeedVeh = nullptr;
    static float s_lastVehHealth = 1000.0f;
    static DWORD s_lastFrameTick = 0;
    static int s_heldTopGear = 1;

    DWORD nowTick = GetTickCount();
    float dt = (s_lastFrameTick != 0) ? ((nowTick - s_lastFrameTick) / 1000.0f) : (1.0f / 60.0f);
    if (dt < 0.001f) dt = 0.001f;
    if (dt > 0.25f)  dt = 0.25f;
    s_lastFrameTick = nowTick;

    if (pVeh != s_pLastSpeedVeh)
    {
        s_pLastSpeedVeh = pVeh;
        s_smoothedSpeed = rawKmh;
        s_lastVehHealth = pVeh->m_fHealth;
        s_heldTopGear = pVeh->m_nCurrentGear;
    }

    const bool fullThrottle = (pVeh->m_fGasPedal > 0.70f) &&
                              (pVeh->m_fBreakPedal < 0.05f) &&
                              (!pVeh->bIsHandbrakeOn);
    const bool noCollision = (pVeh->m_fHealth >= s_lastVehHealth - 0.5f);
    s_lastVehHealth = pVeh->m_fHealth;

    CVector fwd = pVeh->GetForward();
    const float fwdDot = fwd.x * vel.x + fwd.y * vel.y;
    const float horizSpd = sqrtf(vel.x * vel.x + vel.y * vel.y);
    const float straightCos = (horizSpd > 0.05f) ? (fwdDot / horizSpd) : 1.0f;

    // Prevent top-speed 5th->4th gear bounce (e.g. Infernus 197 -> 176 -> 197 km/h) or server sync dips
    // while the player is holding full throttle straight ahead without braking or colliding.
    if (rawKmh >= s_smoothedSpeed)
    {
        float alphaUp = 1.0f - expf(-14.0f * dt);
        s_smoothedSpeed += (rawKmh - s_smoothedSpeed) * alphaUp;
    }
    else if (fullThrottle && noCollision && straightCos > 0.94f &&
             s_smoothedSpeed > 116.0f && rawKmh > s_smoothedSpeed * 0.82f)
    {
        // Hold steady across transient gear/sync drops at full throttle (max 1.2 km/h per second decay)
        float maxDrop = 1.2f * dt;
        if (s_smoothedSpeed - rawKmh > maxDrop)
            s_smoothedSpeed -= maxDrop;
        else
            s_smoothedSpeed = rawKmh;
    }
    else
    {
        float alphaDown = 1.0f - expf(-12.0f * dt);
        s_smoothedSpeed += (rawKmh - s_smoothedSpeed) * alphaDown;
    }

    if (rawKmh < 0.8f && s_smoothedSpeed < 1.5f)
        s_smoothedSpeed = 0.0f;

    float dispSpeed = (Config::GetUnit() == 0) ? s_smoothedSpeed : (s_smoothedSpeed * 0.621371f);
    int intSpeed = static_cast<int>(roundf(dispSpeed));
    if (intSpeed < 0) intSpeed = 0;

    // Gear detection (also stabilized against 5->4->5 top-speed bounce while holding full throttle)
    std::string gearStr = "1";
    if (rawKmh < 0.6f)
    {
        gearStr = "P";
        s_heldTopGear = 1;
    }
    else
    {
        if (fwdDot < -0.012f)
        {
            gearStr = "R";
            s_heldTopGear = 1;
        }
        else
        {
            int g = pVeh->m_nCurrentGear;
            if (g <= 0) g = 1;
            if (fullThrottle && noCollision && s_smoothedSpeed > 152.0f && g < s_heldTopGear && rawKmh > s_smoothedSpeed * 0.82f)
            {
                g = s_heldTopGear;
            }
            else
            {
                s_heldTopGear = g;
            }
            gearStr = std::to_string(g);
        }
    }

    // RPM Simulation
    float gearMax = 45.0f;
    int g = pVeh->m_nCurrentGear;
    if (g <= 1) gearMax = 45.0f;
    else if (g == 2) gearMax = 80.0f;
    else if (g == 3) gearMax = 125.0f;
    else if (g == 4) gearMax = 170.0f;
    else gearMax = 230.0f;

    float targetRpm = (rawKmh / gearMax);
    targetRpm = fmodf(targetRpm, 1.0f);
    if (pVeh->m_fGasPedal > 0.05f) targetRpm += pVeh->m_fGasPedal * 0.12f;
    if (targetRpm < 0.12f) targetRpm = 0.12f;
    if (targetRpm > 1.0f) targetRpm = 1.0f;
    s_smoothedRpm = s_smoothedRpm * 0.82f + targetRpm * 0.18f;

    // Health calculation
    float rawHp = pVeh->m_fHealth;
    float hpPct = (rawHp - 250.0f) / 750.0f;
    if (hpPct < 0.0f) hpPct = 0.0f;
    if (hpPct > 1.0f) hpPct = 1.0f;
    int hpInt = static_cast<int>(roundf(hpPct * 100.0f));

    // Fuel calculation (Server sync with fallback to local simulation)
    bool hasServerFuel = false;
    int sFuel = SampUtils::GetVehicleFuel(pVeh, &hasServerFuel);
    int fuelInt = 100;
    float fuelPct = 1.0f;

    if (hasServerFuel)
    {
        fuelInt = sFuel;
        fuelPct = static_cast<float>(sFuel) / 100.0f;
        s_simulatedFuel = static_cast<float>(sFuel);
    }
    else
    {
        if (pVeh->bEngineOn)
        {
            s_simulatedFuel -= 0.0003f + (rawKmh / 250.0f) * 0.0008f;
            if (s_simulatedFuel < 5.0f) s_simulatedFuel = 100.0f;
        }
        fuelInt = static_cast<int>(roundf(s_simulatedFuel));
        fuelPct = s_simulatedFuel / 100.0f;
    }
    if (fuelPct < 0.0f) fuelPct = 0.0f;
    if (fuelPct > 1.0f) fuelPct = 1.0f;

    // Door Lock detection
    bool isLocked = SampUtils::IsVehicleLocked(pVeh);

    const float odoDist = SampUtils::GetVehicleOdometer(pVeh);

    // Hide fuel gauge on non-fuel vehicles (Maverick, helis, planes, bicycles, boats) unless server reports fuel
    s_showFuelForVeh = hasServerFuel || !IsNonFuelVehicleModel(pVeh->m_nModelIndex);
    s_inHudRender = true;

    // Dispatch to style (0 = Linear [Default], 1 = GTA 6, 2 = Classic Analog, 3 = Racing Dial)
    if (Config::GetStyle() == 0)
    {
        RenderLinearCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else if (Config::GetStyle() == 1)
    {
        RenderGta6Cluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else if (Config::GetStyle() == 2)
    {
        RenderClassicAnalogCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else if (Config::GetStyle() == 3)
    {
        RenderRacingCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else if (Config::GetStyle() == 4)
    {
        RenderLimeArcCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else if (Config::GetStyle() == 6)
    {
        RenderLinearStripCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else if (Config::GetStyle() == 8)
    {
        DrawPulse(pDevice, screenW - (Config::GetOffsetX()+260.f)*scale,
                  screenH - (Config::GetOffsetY()+108.f)*scale, scale, intSpeed,
                  hpInt, fuelInt, isLocked, pVeh->bLightsOn, pVeh->bEngineOn, odoDist,
                  s_pFontPlainNum, s_pFontPlainOdo);
    }
    else if (Config::GetStyle() == 9)
    {
        const float boldS = kDigitalBoldScale * scale;
        const bool showFuel = ShouldShowFuel();
        const bool showOdo  = ShouldShowOdometer(odoDist);
        const float contentH = 160.0f - (showFuel ? 0.0f : 25.0f) - (showOdo ? 0.0f : 33.0f);
        DrawDigitalBold(pDevice,
                        screenW - Config::GetOffsetX() * scale - 192.0f * boldS,
                        screenH - Config::GetOffsetY() * scale - contentH * boldS,
                        boldS, intSpeed, hpInt, fuelInt, isLocked,
                        pVeh->bLightsOn != 0, pVeh->bEngineOn != 0, odoDist,
                        s_pFontBoldSpd, s_pFontBoldUnit, s_pFontBoldHp, s_pFontBoldOdo, s_pFontBoldKm);
    }
    else if (Config::GetStyle() == 7)
    {
        RenderPlainCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }
    else
    {
        RenderMinimalArcCluster(pDevice, pVeh, scale, screenW, screenH, intSpeed, gearStr, hpInt, hpPct, fuelInt, fuelPct, isLocked, odoDist);
    }

    s_inHudRender = false;

    // Apply captured D3D9 state
    if (s_pCachedStateBlock)
        s_pCachedStateBlock->Apply();

    // Restore transforms
    pDevice->SetTransform(D3DTS_WORLD, &matWorld);
    pDevice->SetTransform(D3DTS_VIEW, &matView);
    pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
    pDevice->SetViewport(&vp);

    // Invalidate RenderWare cache
    *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
}

void Speedometer::RenderGta6Cluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                   int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    const bool showHp = Config::ShowHealth();
    const bool showFuel = ShouldShowFuel();
    const bool hasBars = (showHp || showFuel);

    // Sizing: Increased dial radius from 64px to 82px (164px dial diameter)
    const float dialR = 82.0f * scale;
    const float arcThick = 7.5f * scale;

    const float clusterW = (hasBars ? 276.0f : 194.0f) * scale;
    const float clusterH = 194.0f * scale;
    const float clusterX = screenW - (Config::GetOffsetX() * scale) - clusterW;
    const float clusterY = screenH - (Config::GetOffsetY() * scale) - clusterH;
    const float kPi = 3.14159265f;

    // 1. Optional background card (default OFF for pure minimalism)
    if (Config::ShowBackground())
    {
        DrawRoundedRect(pDevice, clusterX, clusterY, clusterW, clusterH, 12.0f * scale, COL_BG);
        DrawBorderRect(pDevice, clusterX, clusterY, clusterW, clusterH, 1.0f, COL_LINE);
        DrawFilledRect(pDevice, clusterX + 16.0f * scale, clusterY, clusterW - 32.0f * scale, 2.5f * scale, D3DCOLOR_ARGB(255, 244, 114, 182));
    }

    // 2. Circular Dial Center & Radius
    const float dialCx = clusterX + 97.0f * scale;
    const float dialCy = clusterY + 97.0f * scale;

    // Dark semi-transparent dial disc backing
    DrawFilledCircle(pDevice, dialCx, dialCy, dialR + 3.0f * scale, D3DCOLOR_ARGB(210, 18, 18, 24), 48);
    DrawArc(pDevice, dialCx, dialCy, dialR + 3.0f * scale, 1.2f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(140, 45, 45, 60), 48);

    // Tachometer / Speed Arc (270 degrees sweep: 135 deg -> 405 deg)
    const float arcStart = 0.75f * kPi;
    const float arcSpan = 1.50f * kPi;

    // Track background
    DrawArc(pDevice, dialCx, dialCy, dialR, arcThick, arcStart, arcStart + arcSpan, D3DCOLOR_ARGB(240, 37, 39, 47), 48);
    DrawArc(pDevice, dialCx, dialCy, dialR + arcThick * 0.5f + 0.6f, 1.0f, arcStart, arcStart + arcSpan, D3DCOLOR_ARGB(180, 0, 0, 0), 48);
    DrawArc(pDevice, dialCx, dialCy, dialR - arcThick * 0.5f - 0.6f, 1.0f, arcStart, arcStart + arcSpan, D3DCOLOR_ARGB(180, 0, 0, 0), 48);

    // Radial tick marks along the arc track
    for (int t = 0; t <= 8; ++t)
    {
        float tickAng = arcStart + arcSpan * (static_cast<float>(t) / 8.0f);
        DrawRadialTick(pDevice, dialCx, dialCy, dialR - arcThick * 0.5f, dialR + arcThick * 0.5f, tickAng, 1.8f * scale, D3DCOLOR_ARGB(90, 255, 255, 255));
    }

    // Filled Progress Arc (RPM or Speed)
    float prog = Config::ShowRpm() ? s_smoothedRpm : (static_cast<float>(intSpeed) / 200.0f);
    if (prog < 0.0f) prog = 0.0f;
    if (prog > 1.0f) prog = 1.0f;
    if (prog > 0.02f)
    {
        DWORD progCol;
        if (prog > 0.85f)
            progCol = D3DCOLOR_ARGB(255, 244, 114, 182); // Neon Hot Pink
        else if (prog > 0.65f)
            progCol = D3DCOLOR_ARGB(255, 167, 139, 250); // Pastel Lavender
        else
            progCol = D3DCOLOR_ARGB(255, 45, 212, 191);  // Mint Cyan

        DrawArc(pDevice, dialCx, dialCy, dialR, arcThick, arcStart, arcStart + arcSpan * prog, progCol, 48);

        // White divider cap tick at current progress point
        float endAng = arcStart + arcSpan * prog;
        DrawRadialTick(pDevice, dialCx, dialCy, dialR - arcThick * 0.5f - 1.5f, dialR + arcThick * 0.5f + 1.5f, endAng, 2.5f * scale, D3DCOLOR_ARGB(255, 255, 255, 255));
    }

    // Gear Badge (Top inside dial)
    if (Config::ShowGear())
    {
        const float gearW = 28.0f * scale;
        const float gearH = 20.0f * scale;
        const float gearX = dialCx - gearW * 0.5f;
        const float gearY = dialCy - 52.0f * scale;

        DrawRoundedRect(pDevice, gearX, gearY, gearW, gearH, 4.0f * scale, D3DCOLOR_ARGB(230, 24, 24, 32));
        DrawBorderRect(pDevice, gearX, gearY, gearW, gearH, 1.2f * scale, (gearStr == "R") ? D3DCOLOR_ARGB(255, 239, 68, 68) : D3DCOLOR_ARGB(200, 167, 139, 250));
        DrawTextWithOutline(s_pFontGear, gearStr.c_str(), gearX, gearY + 1.0f * scale, gearW, gearH,
            (gearStr == "R") ? D3DCOLOR_ARGB(255, 239, 68, 68) : COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.5f);
    }

    // Digital Speed (Hero number centered directly on dialCx)
    char speedBuf[16];
    sprintf_s(speedBuf, "%d", intSpeed);

    const float speedW = 160.0f * scale;
    const float speedH = 44.0f * scale;
    const float speedX = dialCx - speedW * 0.5f;
    const float speedY = Config::ShowGear() ? (dialCy - 32.0f * scale) : (dialCy - 34.0f * scale);

    // Speed Digits (Always centered directly on dialCx)
    DrawTextWithOutline(s_pFontSpeed, speedBuf, speedX, speedY, speedW, speedH,
        COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 2.0f);

    // Speed Unit (KM/H or MPH centered directly beneath the speed digits with clear gap)
    const char* unitStr = (Config::GetUnit() == 0) ? "KM/H" : "MPH";
    const float unitW = 100.0f * scale;
    const float unitH = 14.0f * scale;
    const float unitX = dialCx - unitW * 0.5f;
    const float unitY = dialCy + 14.0f * scale;

    DrawTextWithOutline(s_pFontUnit, unitStr, unitX, unitY, unitW, unitH,
        D3DCOLOR_ARGB(255, 148, 148, 163), D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.5f);

    // Odometer (Total KM / MI centered below unit)
    if (ShouldShowOdometer(odoDist))
    {
        char odoBuf[32];
        FormatOdometer(odoDist, odoBuf, sizeof(odoBuf), Config::GetUnit() != 0);
        const float odoW = 130.0f * scale;
        const float odoH = 14.0f * scale;
        const float odoX = dialCx - odoW * 0.5f;
        const float odoY = dialCy + 31.0f * scale;
        DrawTextWithOutline(s_pFontOdo, odoBuf, odoX, odoY, odoW, odoH,
            D3DCOLOR_ARGB(245, 215, 220, 235), D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.5f);
    }

    // Indicator cluster row (Lower quadrant inside dial): Headlights | Lock | Engine
    const float indCy = ShouldShowOdometer(odoDist) ? (dialCy + 57.0f * scale) : (dialCy + 46.0f * scale);
    const float indR = 6.0f * scale;
    const float lockSz = 13.0f * scale;
    DWORD lockFill = isLocked ? D3DCOLOR_ARGB(255, 244, 114, 182) : D3DCOLOR_ARGB(255, 45, 212, 191);

    bool isEngineRunning = (pVeh->bEngineOn != 0) || (intSpeed > 3);

    if (Config::ShowLights())
    {
        const float lightCx = dialCx - 26.0f * scale;
        DrawHeadlightIndicator(pDevice, lightCx, indCy, indR, (pVeh->bLightsOn != 0));

        DrawVectorLock(pDevice, dialCx, indCy, lockSz, isLocked, lockFill, D3DCOLOR_ARGB(255, 255, 255, 255));

        const float engineCx = dialCx + 26.0f * scale;
        DrawEngineIndicator(pDevice, engineCx, indCy, indR, isEngineRunning);
    }
    else
    {
        // When lights indicator is off, center Lock and Engine symmetrically
        const float lockCx = dialCx - 14.0f * scale;
        DrawVectorLock(pDevice, lockCx, indCy, lockSz, isLocked, lockFill, D3DCOLOR_ARGB(255, 255, 255, 255));

        const float engineCx = dialCx + 14.0f * scale;
        DrawEngineIndicator(pDevice, engineCx, indCy, indR, isEngineRunning);
    }

    // 3. Right Flank: 2 Vertical Bars (Health & Fuel) - increased to 102px height
    if (hasBars)
    {
        const float trackW = 13.0f * scale;
        const float trackH = 102.0f * scale;
        const float badgeR = 14.0f * scale;
        const float badgeCy = dialCy - 58.0f * scale;
        const float trackY = badgeCy + 18.0f * scale;

        float hpColX = dialCx + dialR + 20.0f * scale;
        float fuelColX = hpColX + 34.0f * scale;

        if (showHp && !showFuel) hpColX = dialCx + dialR + 26.0f * scale;
        if (!showHp && showFuel) fuelColX = dialCx + dialR + 26.0f * scale;

        // Vehicle Health Bar (Pastel Pink)
        if (showHp)
        {
            // Badge Disc & Outline
            DrawFilledCircle(pDevice, hpColX + trackW * 0.5f, badgeCy, badgeR, D3DCOLOR_ARGB(255, 24, 24, 28), 24);
            DrawArc(pDevice, hpColX + trackW * 0.5f, badgeCy, badgeR, 1.5f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(255, 0, 0, 0), 24);
            // Heart Icon inside Badge
            DrawVectorHeart(pDevice, hpColX + trackW * 0.5f, badgeCy, 6.5f * scale, D3DCOLOR_ARGB(255, 244, 143, 177), 0);

            // Track
            DrawRoundedRect(pDevice, hpColX, trackY, trackW, trackH, 4.0f * scale, D3DCOLOR_ARGB(240, 37, 39, 47));
            DrawBorderRect(pDevice, hpColX, trackY, trackW, trackH, 1.5f * scale, D3DCOLOR_ARGB(255, 0, 0, 0));

            // 50% Threshold Marker
            DrawFilledRect(pDevice, hpColX + 1.0f, trackY + trackH * 0.5f, trackW - 2.0f, 1.5f * scale, D3DCOLOR_ARGB(120, 255, 255, 255));

            // Fill (Bottom to Top)
            float fillHp = trackH * hpPct;
            if (fillHp > 1.5f)
            {
                float fillY = trackY + trackH - fillHp;
                DWORD hpCol = (hpInt > 50) ? D3DCOLOR_ARGB(255, 244, 143, 177) : (hpInt > 25 ? D3DCOLOR_ARGB(255, 251, 191, 36) : D3DCOLOR_ARGB(255, 239, 68, 68));
                DrawRoundedRect(pDevice, hpColX + 1.0f, fillY, trackW - 2.0f, fillHp - 1.0f, 3.0f * scale, hpCol);
                DrawFilledRect(pDevice, hpColX + 1.0f, fillY, trackW - 2.0f, 2.0f * scale, D3DCOLOR_ARGB(255, 255, 255, 255));
            }

            // Percentage Text below bar
            char hpStr[16];
            sprintf_s(hpStr, "%d%%", hpInt);
            DWORD hpTextCol = (hpInt > 50) ? D3DCOLOR_ARGB(255, 244, 143, 177) : (hpInt > 25 ? D3DCOLOR_ARGB(255, 251, 191, 36) : D3DCOLOR_ARGB(255, 239, 68, 68));
            DrawTextWithOutline(s_pFontSmall, hpStr, hpColX - 12.0f * scale, trackY + trackH + 4.0f * scale, 36.0f * scale, 16.0f * scale,
                hpTextCol, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.2f);
        }

        // Fuel / Gas Bar (Cyan Teal)
        if (showFuel)
        {
            // Badge Disc & Outline
            DrawFilledCircle(pDevice, fuelColX + trackW * 0.5f, badgeCy, badgeR, D3DCOLOR_ARGB(255, 24, 24, 28), 24);
            DrawArc(pDevice, fuelColX + trackW * 0.5f, badgeCy, badgeR, 1.5f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(255, 0, 0, 0), 24);
            // Lightning Bolt Icon inside Badge
            DrawVectorLightning(pDevice, fuelColX + trackW * 0.5f, badgeCy, 8.5f * scale, 12.0f * scale, D3DCOLOR_ARGB(255, 45, 212, 191), 0);

            // Track
            DrawRoundedRect(pDevice, fuelColX, trackY, trackW, trackH, 4.0f * scale, D3DCOLOR_ARGB(240, 37, 39, 47));
            DrawBorderRect(pDevice, fuelColX, trackY, trackW, trackH, 1.5f * scale, D3DCOLOR_ARGB(255, 0, 0, 0));

            // Fill (Bottom to Top)
            float fillFuel = trackH * fuelPct;
            if (fillFuel > 1.5f)
            {
                float fillFuelY = trackY + trackH - fillFuel;
                DWORD fuelCol = (fuelInt > 20) ? D3DCOLOR_ARGB(255, 45, 212, 191) : D3DCOLOR_ARGB(255, 239, 68, 68);
                DrawRoundedRect(pDevice, fuelColX + 1.0f, fillFuelY, trackW - 2.0f, fillFuel - 1.0f, 3.0f * scale, fuelCol);
                DrawFilledRect(pDevice, fuelColX + 1.0f, fillFuelY, trackW - 2.0f, 2.0f * scale, D3DCOLOR_ARGB(255, 255, 255, 255));
            }

            // Percentage Text below bar
            char fuelStr[16];
            sprintf_s(fuelStr, "%d%%", fuelInt);
            DWORD fuelTextCol = (fuelInt > 20) ? D3DCOLOR_ARGB(255, 45, 212, 191) : D3DCOLOR_ARGB(255, 255, 96, 44);
            DrawTextWithOutline(s_pFontSmall, fuelStr, fuelColX - 12.0f * scale, trackY + trackH + 4.0f * scale, 36.0f * scale, 16.0f * scale,
                fuelTextCol, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.2f);
        }
    }
}

void Speedometer::RenderLinearCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                     int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    const float clusterW = 270.0f * scale;
    const float clusterH = 104.0f * scale;
    const float clusterX = screenW - (Config::GetOffsetX() * scale) - clusterW;
    const float clusterY = screenH - (Config::GetOffsetY() * scale) - clusterH;

    // 1. Sleek Dark OLED Capsule Card (Optional, default OFF for pure minimalism)
    if (Config::ShowBackground())
    {
        DrawRoundedRect(pDevice, clusterX, clusterY, clusterW, clusterH, 8.0f * scale, COL_BG);
        DrawBorderRect(pDevice, clusterX, clusterY, clusterW, clusterH, 1.0f, COL_LINE);
        DrawFilledRect(pDevice, clusterX + 8.0f * scale, clusterY, clusterW - 16.0f * scale, 2.0f * scale, COL_PURPLE);
    }

    // 2. RPM Progress Arc (Curved sweeping arc on the left)
    if (Config::ShowRpm())
    {
        const float arcCx = clusterX + 44.0f * scale;
        const float arcCy = clusterY + 52.0f * scale;
        const float arcRadius = 32.0f * scale;
        const float arcThickness = 4.5f * scale;

        const float arcStart = 2.45f;         // ~140 degrees (bottom-left)
        const float arcTotalSpan = 4.45f;     // Sweeps over the top to bottom-right

        // Background track
        DWORD rpmTrackCol = Config::ShowBackground() ? COL_SEG_BG : D3DCOLOR_ARGB(140, 25, 25, 32);
        DrawArc(pDevice, arcCx, arcCy, arcRadius, arcThickness, arcStart, arcStart + arcTotalSpan, rpmTrackCol, 32);

        // Filled RPM progress
        float activeSpan = arcTotalSpan * s_smoothedRpm;
        if (activeSpan > 0.05f)
        {
            DWORD rpmColor = (s_smoothedRpm > 0.85f) ? COL_RED :
                             (s_smoothedRpm > 0.70f) ? COL_AMBER : COL_PURPLE;
            DrawArc(pDevice, arcCx, arcCy, arcRadius, arcThickness, arcStart, arcStart + activeSpan, rpmColor, 32);
        }

        // Inner Gear Pill Badge in center of RPM Arc
        if (Config::ShowGear())
        {
            const float gearW = 24.0f * scale;
            const float gearH = 24.0f * scale;
            const float gearX = arcCx - gearW * 0.5f;
            const float gearY = arcCy - gearH * 0.5f;

            DrawRoundedRect(pDevice, gearX, gearY, gearW, gearH, 4.0f * scale, Config::ShowBackground() ? COL_SEG_ACT : D3DCOLOR_ARGB(190, 15, 15, 20));
            DrawBorderRect(pDevice, gearX, gearY, gearW, gearH, 1.0f, (gearStr == "R") ? COL_RED : COL_PURPLE);
            DrawTextWithOutline(s_pFontGear, gearStr.c_str(), gearX, gearY + 3.0f * scale, gearW, gearH,
                COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.5f);
        }
    }

    // 3. Digital Speed Value & Unit Badge (Left / Mid Section)
    const float speedAreaX = clusterX + (Config::ShowRpm() ? 86.0f * scale : 18.0f * scale);
    const float speedAreaY = clusterY + 10.0f * scale;

    char speedBuf[16];
    sprintf_s(speedBuf, "%d", intSpeed);
    DrawTextWithOutline(s_pFontSpeed, speedBuf, speedAreaX, speedAreaY, 58.0f * scale, 44.0f * scale,
        COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_LEFT | DT_SINGLELINE, 2.0f);

    const char* unitStr = (Config::GetUnit() == 0) ? "KM/H" : "MPH";
    DrawTextWithOutline(s_pFontUnit, unitStr, speedAreaX + 60.0f * scale, speedAreaY + 22.0f * scale, 40.0f * scale, 18.0f * scale,
        COL_MUTED, D3DCOLOR_ARGB(255, 0, 0, 0), DT_LEFT | DT_SINGLELINE, 1.5f);

    // 4. Right-Aligned Telemetry (Odometer & Indicators)
    // Odometer (Total KM / MI) docked cleanly at top-right
    if (ShouldShowOdometer(odoDist))
    {
        char odoBuf[32];
        FormatOdometer(odoDist, odoBuf, sizeof(odoBuf), Config::GetUnit() != 0);
        const float odoW = 90.0f * scale;
        const float odoX = clusterX + clusterW - 14.0f * scale - odoW;
        DrawTextWithOutline(s_pFontSmall, odoBuf, odoX, clusterY + 12.0f * scale, odoW, 14.0f * scale,
            COL_MUTED, D3DCOLOR_ARGB(255, 0, 0, 0), DT_RIGHT | DT_SINGLELINE, 1.2f);
    }

    // Indicators (Lock, Headlights, Engine) aligned to the right below odometer
    const float indY = ShouldShowOdometer(odoDist) ? (clusterY + 34.0f * scale) : (clusterY + 22.0f * scale);
    float indRx = clusterX + clusterW - 20.0f * scale;

    // Door Lock indicator (rightmost)
    const DWORD lockFill = isLocked ? D3DCOLOR_ARGB(255, 244, 114, 182) : D3DCOLOR_ARGB(255, 45, 212, 191);
    DrawVectorLock(pDevice, indRx, indY, 12.0f * scale, isLocked, lockFill, D3DCOLOR_ARGB(255, 255, 255, 255));
    indRx -= 20.0f * scale;

    // Headlight indicator
    if (Config::ShowLights())
    {
        DrawHeadlightIndicator(pDevice, indRx, indY, 4.5f * scale, (pVeh->bLightsOn != 0));
        indRx -= 20.0f * scale;
    }

    // Engine On/Off indicator
    DrawEngineIndicator(pDevice, indRx, indY, 4.5f * scale, (pVeh->bEngineOn != 0));

    // 5. Vehicle Status Bars (Health & Fuel)
    const float barX = clusterX + (Config::ShowRpm() ? 86.0f * scale : 18.0f * scale);
    const float barW = clusterW - (barX - clusterX) - 14.0f * scale;
    const float barH = 5.0f * scale;
    DWORD barTrackCol = Config::ShowBackground() ? COL_SEG_BG : D3DCOLOR_ARGB(150, 15, 15, 22);

    // Row 1: Vehicle Health (HP)
    if (Config::ShowHealth())
    {
        const float hpY = clusterY + 62.0f * scale;
        DrawTextWithOutline(s_pFontSmall, "HP", barX - 1.0f, hpY - 11.0f * scale, 24.0f * scale, 12.0f * scale, COL_MUTED, D3DCOLOR_ARGB(255, 0, 0, 0), DT_LEFT, 1.2f);

        char hpStr[16];
        sprintf_s(hpStr, "%d%%", hpInt);
        DrawTextWithOutline(s_pFontSmall, hpStr, barX + barW - 28.0f * scale, hpY - 11.0f * scale, 28.0f * scale, 12.0f * scale,
            (hpInt > 50) ? COL_GREEN : (hpInt > 25 ? COL_AMBER : COL_RED), D3DCOLOR_ARGB(255, 0, 0, 0), DT_RIGHT, 1.2f);

        DrawFilledRect(pDevice, barX, hpY, barW, barH, barTrackCol);
        DrawBorderRect(pDevice, barX, hpY, barW, barH, 1.0f, D3DCOLOR_ARGB(120, 35, 35, 45));
        DrawFilledRect(pDevice, barX, hpY, barW * hpPct, barH, (hpInt > 50) ? COL_GREEN : (hpInt > 25 ? COL_AMBER : COL_RED));
    }

    // Row 2: Fuel Status
    if (ShouldShowFuel())
    {
        const float fuelY = clusterY + 84.0f * scale;
        DrawTextWithOutline(s_pFontSmall, "FUEL", barX - 1.0f, fuelY - 11.0f * scale, 26.0f * scale, 12.0f * scale, COL_MUTED, D3DCOLOR_ARGB(255, 0, 0, 0), DT_LEFT, 1.2f);

        char fuelStr[16];
        sprintf_s(fuelStr, "%d%%", fuelInt);
        DrawTextWithOutline(s_pFontSmall, fuelStr, barX + barW - 28.0f * scale, fuelY - 11.0f * scale, 28.0f * scale, 12.0f * scale,
            (fuelInt > 20) ? COL_PURPLE : D3DCOLOR_ARGB(255, 255, 96, 44), D3DCOLOR_ARGB(255, 0, 0, 0), DT_RIGHT, 1.2f);

        DrawFilledRect(pDevice, barX, fuelY, barW, barH, barTrackCol);
        DrawBorderRect(pDevice, barX, fuelY, barW, barH, 1.0f, D3DCOLOR_ARGB(120, 35, 35, 45));
        DrawFilledRect(pDevice, barX, fuelY, barW * fuelPct, barH, (fuelInt > 20) ? COL_PURPLE : D3DCOLOR_ARGB(255, 255, 96, 44));
    }
}

void Speedometer::RenderClassicAnalogCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                            int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    const float clusterW = 230.0f * scale;
    const float clusterH = 230.0f * scale;
    const float clusterX = screenW - (Config::GetOffsetX() * scale) - clusterW;
    const float clusterY = screenH - (Config::GetOffsetY() * scale) - clusterH;

    // Optional background card if user enables ShowBackground
    if (Config::ShowBackground())
    {
        DrawRoundedRect(pDevice, clusterX, clusterY, clusterW, clusterH, 14.0f * scale, COL_BG);
        DrawBorderRect(pDevice, clusterX, clusterY, clusterW, clusterH, 1.0f, COL_LINE);
        DrawFilledRect(pDevice, clusterX + 20.0f * scale, clusterY, clusterW - 40.0f * scale, 2.5f * scale, COL_PURPLE);
    }

    const float dialCx = clusterX + clusterW * 0.5f;
    const float dialCy = clusterY + clusterH * 0.5f;
    const float dialR = 110.0f * scale;
    const float kPi = 3.14159265f;

    // 1. Classic Pod Face: Dark Charcoal circle (#0a0c11) with Bezel Border (#2a3344)
    // In SVG: <circle cx="130" cy="130" r="124" fill="#0a0c11" stroke="#2a3344" stroke-width="4"/>
    DrawFilledCircle(pDevice, dialCx, dialCy, dialR, D3DCOLOR_ARGB(245, 10, 12, 17), 48);
    DrawArc(pDevice, dialCx, dialCy, dialR - 1.5f * scale, 3.5f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(255, 42, 51, 68), 48);

    // Inner Concentric Ring: <circle cx="130" cy="130" r="118" fill="none" stroke="#161c27"/>
    const float innerRingR = (118.0f / 124.0f) * dialR;
    DrawArc(pDevice, dialCx, dialCy, innerRingR, 1.5f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(255, 22, 28, 39), 48);

    // 2. Speedometer Gauge Scale & Ticks
    // In SVG: 270 degree sweep from -225 deg (135 deg rad) to +45 deg (rad 0.785)
    // for (let v = 0; v <= MAX; v += 10) ... big = v % 20 == 0 ... stroke = v > 200 ? '#ef4444' : '#9aa6bd'
    const bool isMph = (Config::GetUnit() != 0);
    const float maxGauge = isMph ? 160.0f : 260.0f;
    const int redlineSpeed = isMph ? 120 : 200;
    const int step = 10;
    const int bigStep = 20;

    for (int v = 0; v <= static_cast<int>(maxGauge); v += step)
    {
        const float p = static_cast<float>(v) / maxGauge;
        const float deg = -225.0f + 270.0f * p;
        const float rad = deg * (kPi / 180.0f);
        const bool big = (v % bigStep == 0);

        const float rIn = (big ? 100.0f : 106.0f) / 124.0f * dialR;
        const float rOut = 115.0f / 124.0f * dialR;
        const float tickThick = (big ? 2.5f : 1.2f) * scale;
        const DWORD tickCol = (v > redlineSpeed) ? D3DCOLOR_ARGB(255, 239, 68, 68) : D3DCOLOR_ARGB(255, 154, 166, 189);

        DrawRadialTick(pDevice, dialCx, dialCy, rIn, rOut, rad, tickThick, tickCol);

        if (big)
        {
            const float rText = 85.0f / 124.0f * dialR;
            const float tx = dialCx + cosf(rad) * rText;
            const float ty = dialCy + sinf(rad) * rText;

            char numBuf[8];
            sprintf_s(numBuf, "%d", v);
            const DWORD numCol = (v > redlineSpeed) ? D3DCOLOR_ARGB(255, 248, 113, 113) : D3DCOLOR_ARGB(255, 207, 214, 228);

            const float numW = 28.0f * scale;
            const float numH = 14.0f * scale;
            DrawTextWithOutline(s_pFontSmall, numBuf, tx - numW * 0.5f, ty - numH * 0.5f, numW, numH,
                numCol, D3DCOLOR_ARGB(220, 0, 0, 0), DT_CENTER | DT_VCENTER | DT_SINGLELINE, 1.0f);
        }
    }

    // 3. Top Indicators: Gear & Headlights
    const float topY = dialCy - (42.0f / 124.0f) * dialR;
    if (Config::ShowGear())
    {
        const float gearW = 22.0f * scale;
        const float gearH = 18.0f * scale;
        const float gearX = dialCx - gearW * 0.5f;
        const float gearY = topY - gearH * 0.5f;

        DrawRoundedRect(pDevice, gearX, gearY, gearW, gearH, 3.0f * scale, COL_SEG_ACT);
        DrawBorderRect(pDevice, gearX, gearY, gearW, gearH, 1.2f * scale, (gearStr == "R") ? COL_RED : COL_LINE2);
        DrawTextWithOutline(s_pFontGear, gearStr.c_str(), gearX, gearY + 0.5f * scale, gearW, gearH,
            COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.2f);
    }

    if (Config::ShowLights())
    {
        const float lightCx = Config::ShowGear() ? (dialCx - 28.0f * scale) : dialCx;
        DrawHeadlightIndicator(pDevice, lightCx, topY, 4.5f * scale, (pVeh->bLightsOn != 0));
    }

    // 4. Odometer Display (if enabled)
    // Classic mechanical / LCD roller box situated between center hub and speed readout
    if (ShouldShowOdometer(odoDist))
    {
        const float odoW = 74.0f * scale;
        const float odoH = 15.0f * scale;
        const float odoX = dialCx - odoW * 0.5f;
        const float odoY = dialCy + (18.0f / 124.0f) * dialR;

        DrawRoundedRect(pDevice, odoX, odoY, odoW, odoH, 2.5f * scale, D3DCOLOR_ARGB(220, 16, 20, 27));
        DrawBorderRect(pDevice, odoX, odoY, odoW, odoH, 1.0f, D3DCOLOR_ARGB(255, 34, 42, 56));

        char odoBuf[32];
        FormatOdometer(odoDist, odoBuf, sizeof(odoBuf), isMph);
        DrawTextWithOutline(s_pFontOdo, odoBuf, odoX, odoY + 0.5f * scale, odoW, odoH,
            COL_TEXT2, D3DCOLOR_ARGB(220, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.0f);
    }

    // 5. Digital Speed Readout & Unit
    // In SVG: <text x="130" y="178" fill="#fff" font-size="26" font-weight="700" text-anchor="middle">${Math.round(S.speed)}</text>
    //         <text x="130" y="192" fill="#6c7890" font-size="9" text-anchor="middle" letter-spacing="2">KM/H</text>
    const float spdY = dialCy + (38.0f / 124.0f) * dialR;
    char spdBuf[16];
    sprintf_s(spdBuf, "%d", intSpeed);
    DrawTextWithOutline(s_pFontMedium, spdBuf, dialCx - 45.0f * scale, spdY, 90.0f * scale, 24.0f * scale,
        COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 2.0f);

    const char* unitStr = isMph ? "MPH" : "KM/H";
    const float unitY = dialCy + (58.0f / 124.0f) * dialR;
    DrawTextWithOutline(s_pFontUnit, unitStr, dialCx - 40.0f * scale, unitY, 80.0f * scale, 14.0f * scale,
        D3DCOLOR_ARGB(255, 108, 120, 144), D3DCOLOR_ARGB(220, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.2f);

    // 6. Bottom Row: Fuel (Left) · Lock (Center) · HP (Right)
    // In SVG:
    // Fuel: <g transform="translate(60,208)"><text fill="${lc}" font-size="10" font-weight="700" ${S.fuel<20?'class="blink"':''}>⛽ ${Math.round(S.fuel)}%</text></g>
    // HP:   <g transform="translate(150,208)"><text fill="${hc}" font-size="10" font-weight="700">♥ ${Math.round(S.hp)}%</text></g>
    // Lock: <g transform="translate(118,214)" style="color:${S.locked?'#4ade80':'#f87171'}">${lock(S.locked,S.locked?'#4ade80':'#f87171',22)}</g>
    const float botRowY = dialCy + (76.0f / 124.0f) * dialR;

    // Fuel Readout
    if (ShouldShowFuel())
    {
        const bool isLowFuel = (fuelInt <= 20);
        DWORD fuelCol = isLowFuel ? D3DCOLOR_ARGB(255, 255, 96, 44) :
                        ((fuelInt < 45) ? D3DCOLOR_ARGB(255, 250, 204, 21) : D3DCOLOR_ARGB(255, 74, 222, 128));
        // Blink animation when fuel is below 20%
        if (isLowFuel && ((GetTickCount() / 350) % 2 == 0))
        {
            fuelCol = D3DCOLOR_ARGB(110, 255, 96, 44);
        }

        const float fuelIconX = dialCx - 58.0f * scale;
        const float fuelIconY = botRowY + 5.0f * scale;
        DrawVectorFuelPump(pDevice, fuelIconX, fuelIconY, 13.0f * scale, fuelCol);

        char fuelStr[16];
        sprintf_s(fuelStr, "%d%%", fuelInt);
        DrawTextWithOutline(s_pFontSmall, fuelStr, dialCx - 48.0f * scale, botRowY, 34.0f * scale, 15.0f * scale,
            fuelCol, D3DCOLOR_ARGB(220, 0, 0, 0), DT_LEFT | DT_SINGLELINE, 1.0f);
    }

    // Vehicle Health / HP Readout
    if (Config::ShowHealth())
    {
        const DWORD hpCol = (hpInt < 20) ? D3DCOLOR_ARGB(255, 239, 68, 68) :
                            ((hpInt < 45) ? D3DCOLOR_ARGB(255, 250, 204, 21) : D3DCOLOR_ARGB(255, 74, 222, 128));

        const float hpHeartX = dialCx + 35.0f * scale;
        const float hpHeartY = botRowY + 6.5f * scale;
        DrawVectorHeart(pDevice, hpHeartX, hpHeartY, 4.8f * scale, hpCol, 0);

        char hpStr[16];
        sprintf_s(hpStr, "%d%%", hpInt);
        DrawTextWithOutline(s_pFontSmall, hpStr, dialCx + 43.0f * scale, botRowY, 34.0f * scale, 15.0f * scale,
            hpCol, D3DCOLOR_ARGB(220, 0, 0, 0), DT_LEFT | DT_SINGLELINE, 1.0f);
    }

    // Vehicle Lock Icon (Center)
    const float lockY = botRowY + 6.0f * scale;
    const DWORD lockCol = isLocked ? D3DCOLOR_ARGB(255, 74, 222, 128) : D3DCOLOR_ARGB(255, 248, 113, 113);
    DrawVectorLock(pDevice, dialCx, lockY, 14.0f * scale, isLocked, lockCol, D3DCOLOR_ARGB(255, 255, 255, 255));

    // 7. Sporty Analog Needle & Center Cap (Drawn on top of dials & telemetry)
    // In SVG:
    // <line x1="130" y1="130" x2="${nx}" y2="${ny}" stroke="#ef4444" stroke-width="3" stroke-linecap="round"/>
    // <circle cx="130" cy="130" r="8" fill="#1c2330" stroke="#ef4444" stroke-width="2"/>
    const float rawDisp = (Config::GetUnit() == 0) ? s_smoothedSpeed : (s_smoothedSpeed * 0.621371f);
    const float pSpeed = std::clamp(rawDisp / maxGauge, 0.0f, 1.0f);
    const float needleDeg = -225.0f + 270.0f * pSpeed;
    const float needleRad = needleDeg * (kPi / 180.0f);

    const float needleLen = (98.0f / 124.0f) * dialR;
    const float tailLen = (18.0f / 124.0f) * dialR;

    const float cosN = cosf(needleRad);
    const float sinN = sinf(needleRad);
    const float nx = -sinN;
    const float ny =  cosN;

    const float tipX = dialCx + cosN * needleLen;
    const float tipY = dialCy + sinN * needleLen;
    const float tailX = dialCx - cosN * tailLen;
    const float tailY = dialCy - sinN * tailLen;

    const float halfBaseW = 2.4f * scale;
    const float halfTipW = 0.8f * scale;

    SpeedoVertex2D needleVerts[4] = {
        { tailX - nx * halfBaseW, tailY - ny * halfBaseW, 0.0f, 1.0f, D3DCOLOR_ARGB(255, 239, 68, 68) },
        { tailX + nx * halfBaseW, tailY + ny * halfBaseW, 0.0f, 1.0f, D3DCOLOR_ARGB(255, 239, 68, 68) },
        { tipX - nx * halfTipW,   tipY - ny * halfTipW,   0.0f, 1.0f, D3DCOLOR_ARGB(255, 255, 95, 95) },
        { tipX + nx * halfTipW,   tipY + ny * halfTipW,   0.0f, 1.0f, D3DCOLOR_ARGB(255, 255, 95, 95) }
    };
    pDevice->SetTexture(0, nullptr);
    pDevice->SetFVF(FVF_SPEEDO2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, needleVerts, sizeof(SpeedoVertex2D));

    // Center Hub Cap
    const float hubR = (8.0f / 124.0f) * dialR;
    DrawFilledCircle(pDevice, dialCx, dialCy, hubR, D3DCOLOR_ARGB(255, 28, 35, 48), 24);
    DrawArc(pDevice, dialCx, dialCy, hubR, 2.0f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(255, 239, 68, 68), 24);
    DrawFilledCircle(pDevice, dialCx, dialCy, hubR * 0.35f, D3DCOLOR_ARGB(255, 207, 214, 228), 12);
}

void Speedometer::RenderRacingCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                     int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    const float clusterW = 240.0f * scale;
    const float clusterH = 240.0f * scale;
    const float clusterX = screenW - (Config::GetOffsetX() * scale) - clusterW;
    const float clusterY = screenH - (Config::GetOffsetY() * scale) - clusterH;

    // Optional background card if user enables ShowBackground
    if (Config::ShowBackground())
    {
        DrawRoundedRect(pDevice, clusterX, clusterY, clusterW, clusterH, 14.0f * scale, COL_BG);
        DrawBorderRect(pDevice, clusterX, clusterY, clusterW, clusterH, 1.0f, COL_LINE);
        DrawFilledRect(pDevice, clusterX + 20.0f * scale, clusterY, clusterW - 40.0f * scale, 2.5f * scale, COL_PURPLE);
    }

    const float dialCx = clusterX + clusterW * 0.46f;
    const float dialCy = clusterY + clusterH * 0.45f;
    const float dialR = 86.0f * scale;
    const float kPi = 3.14159265f;

    const float startAngleRad = 135.0f * (kPi / 180.0f); // 2.3561945f
    const float endAngleRad   = 405.0f * (kPi / 180.0f); // 7.0685835f
    const float sweepAngleRad = 270.0f * (kPi / 180.0f); // 4.712389f

    // Soft dark dial backdrop
    DrawFilledCircle(pDevice, dialCx, dialCy, dialR + 2.0f * scale, D3DCOLOR_ARGB(125, 18, 19, 24), 48);

    // Current RPM calculation & clamp
    const float rpmRatio = std::clamp(s_smoothedRpm, 0.0f, 1.0f);
    const float currentRpmAngle = startAngleRad + rpmRatio * sweepAngleRad;

    // 1. Dynamic Semi-Transparent Purple Pie Wedge (From Start Angle to Current RPM)
    if (Config::ShowRpm() && rpmRatio > 0.01f)
    {
        DrawSectorWedge(pDevice, dialCx, dialCy, dialR - 1.0f * scale, startAngleRad, currentRpmAngle,
                        D3DCOLOR_ARGB(25, 147, 51, 234), D3DCOLOR_ARGB(160, 168, 85, 247), 40);
    }

    // 2. Full Sweep Thin Semi-Transparent White Outer Arc Line
    DrawArc(pDevice, dialCx, dialCy, dialR, 1.8f * scale, startAngleRad, endAngleRad, D3DCOLOR_ARGB(82, 255, 255, 255), 48);

    // 3. 9 Major Ticks evenly spaced inside the arc
    const int numTicks = 9;
    const float tickOuterR = dialR - 3.5f * scale;
    const float tickInnerR = dialR - 13.5f * scale;
    for (int i = 0; i < numTicks; ++i)
    {
        const float frac = static_cast<float>(i) / (numTicks - 1);
        const float ang = startAngleRad + frac * sweepAngleRad;
        const bool isEnd = (i == 0 || i == numTicks - 1);
        const DWORD col = isEnd ? D3DCOLOR_ARGB(140, 255, 255, 255) : D3DCOLOR_ARGB(230, 255, 255, 255);
        const float thick = (isEnd ? 1.8f : 2.6f) * scale;
        DrawRadialTick(pDevice, dialCx, dialCy, tickInnerR, tickOuterR, ang, thick, col);
    }

    // 4. Glowing Purple Active Outer Border Arc
    if (Config::ShowRpm() && rpmRatio > 0.015f)
    {
        DrawArc(pDevice, dialCx, dialCy, dialR, 7.5f * scale, startAngleRad, currentRpmAngle, D3DCOLOR_ARGB(75, 147, 51, 234), 36);
        DrawArc(pDevice, dialCx, dialCy, dialR, 3.8f * scale, startAngleRad, currentRpmAngle, D3DCOLOR_ARGB(255, 192, 132, 252), 36);
    }

    // 5. Red RPM Needle with subtle redline vibration
    float jitterAngle = 0.0f;
    if (rpmRatio > 0.89f)
    {
        jitterAngle = ((static_cast<float>(rand() % 100) / 100.0f) - 0.5f) * 0.02f;
    }
    const float needleAngle = currentRpmAngle + jitterAngle;

    // Dark red back line
    DrawRadialTick(pDevice, dialCx, dialCy, 0.0f, dialR - 1.0f * scale, needleAngle, 4.8f * scale, D3DCOLOR_ARGB(255, 220, 38, 38));
    // Bright red core
    DrawRadialTick(pDevice, dialCx, dialCy, 0.0f, dialR - 1.0f * scale, needleAngle, 2.2f * scale, D3DCOLOR_ARGB(255, 248, 113, 113));

    // Center pivot hub
    const float hubR = 4.5f * scale;
    DrawFilledCircle(pDevice, dialCx, dialCy, hubR, D3DCOLOR_ARGB(255, 24, 26, 32), 16);
    DrawArc(pDevice, dialCx, dialCy, hubR, 1.5f * scale, 0.0f, 2.0f * kPi, D3DCOLOR_ARGB(255, 220, 38, 38), 16);

    // 6. Center Text Stack (Layered cleanly over the needle base)
    // Top: Vehicle Model Name (e.g. "INFERNUS", "NRG-500", "CHEETAH")
    std::string vehName = GetVehicleDisplayName(pVeh);
    DrawTextWithOutline(s_pFontSmall, vehName.c_str(), dialCx - 60.0f * scale, dialCy - 40.0f * scale, 120.0f * scale, 16.0f * scale,
                        D3DCOLOR_ARGB(235, 255, 255, 255), D3DCOLOR_ARGB(220, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.2f);

    // Middle: Large Bold Speed Readout
    char spdBuf[16];
    sprintf_s(spdBuf, "%d", intSpeed);
    DrawTextWithOutline(s_pFontSpeed, spdBuf, dialCx - 60.0f * scale, dialCy - 18.0f * scale, 120.0f * scale, 42.0f * scale,
                        COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 2.2f);

    // Below Speed: Unit Label ("KM/H" or "MPH")
    const bool isMph = (Config::GetUnit() != 0);
    const char* unitStr = isMph ? "MPH" : "KM/H";
    DrawTextWithOutline(s_pFontUnit, unitStr, dialCx - 40.0f * scale, dialCy + 22.0f * scale, 80.0f * scale, 16.0f * scale,
                        COL_PURPLE_H, D3DCOLOR_ARGB(220, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.2f);

    // Bottom: Gear Indicator Number / Letter
    if (Config::ShowGear())
    {
        DrawTextWithOutline(s_pFontGear, gearStr.c_str(), dialCx - 30.0f * scale, dialCy + 38.0f * scale, 60.0f * scale, 24.0f * scale,
                            COL_TEXT, D3DCOLOR_ARGB(255, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.5f);
    }

    // 7. Right-Side Fuel Gauge
    if (ShouldShowFuel())
    {
        const float fuelR = dialR * 1.18f;
        const float fuelBottomAngle = 46.0f * (kPi / 180.0f); // 0.802851f
        const float fuelTopAngle = -9.0f * (kPi / 180.0f);     // -0.157080f
        const float fuelSpan = fuelBottomAngle - fuelTopAngle; // 0.959931f

        // Dark background track arc
        DrawArc(pDevice, dialCx, dialCy, fuelR, 6.0f * scale, fuelTopAngle, fuelBottomAngle, D3DCOLOR_ARGB(180, 20, 22, 28), 16);

        // Fuel color based on percentage
        DWORD fuelCol = (fuelInt < 20) ? D3DCOLOR_ARGB(255, 239, 68, 68) :
                        ((fuelInt < 45) ? D3DCOLOR_ARGB(255, 250, 204, 21) : D3DCOLOR_ARGB(255, 251, 191, 36));
        DWORD fuelGlowCol = (fuelInt < 20) ? D3DCOLOR_ARGB(70, 239, 68, 68) :
                            ((fuelInt < 45) ? D3DCOLOR_ARGB(70, 250, 204, 21) : D3DCOLOR_ARGB(70, 251, 191, 36));

        if (fuelPct > 0.01f)
        {
            const float curFuelTop = fuelBottomAngle - fuelPct * fuelSpan;
            DrawArc(pDevice, dialCx, dialCy, fuelR, 9.0f * scale, curFuelTop, fuelBottomAngle, fuelGlowCol, 16);
            DrawArc(pDevice, dialCx, dialCy, fuelR, 5.0f * scale, curFuelTop, fuelBottomAngle, fuelCol, 16);
        }

        // Gas pump icon positioned just above top of fuel arc
        const float pumpAngle = fuelTopAngle - 0.08f;
        const float pumpX = dialCx + cosf(pumpAngle) * fuelR;
        const float pumpY = dialCy + sinf(pumpAngle) * fuelR;
        const bool isLowFuel = (fuelInt <= 20);
        const DWORD warnCol = isLowFuel ? D3DCOLOR_ARGB(255, 255, 96, 44) : fuelCol;
        DrawVectorFuelPump(pDevice, pumpX, pumpY, 11.5f * scale, warnCol);

        if (Config::ShowFuelBar() || isLowFuel)
        {
            char fuelStr[16];
            sprintf_s(fuelStr, "%d%%", fuelInt);
            DrawTextWithOutline(s_pFontSmall, fuelStr, pumpX - 38.0f * scale, pumpY - 7.0f * scale, 30.0f * scale, 15.0f * scale,
                warnCol, D3DCOLOR_ARGB(220, 0, 0, 0), DT_RIGHT | DT_VCENTER | DT_SINGLELINE, 1.1f);
        }
    }

    // 8. Lower Opening (Odometer badge & Status indicators)
    if (ShouldShowOdometer(odoDist))
    {
        const float odoW = 86.0f * scale;
        const float odoH = 17.0f * scale;
        const float odoX = dialCx - odoW * 0.5f;
        const float odoY = dialCy + 64.0f * scale;

        DrawRoundedRect(pDevice, odoX, odoY, odoW, odoH, 3.5f * scale, COL_SEG_ACT);
        DrawBorderRect(pDevice, odoX, odoY, odoW, odoH, 1.0f, COL_LINE2);

        char odoBuf[32];
        FormatOdometer(odoDist, odoBuf, sizeof(odoBuf), isMph);
        DrawTextWithOutline(s_pFontOdo, odoBuf, odoX, odoY + 1.0f * scale, odoW, odoH,
                            COL_TEXT2, D3DCOLOR_ARGB(220, 0, 0, 0), DT_CENTER | DT_SINGLELINE, 1.0f);
    }

    // Bottom row indicators: Lights, Lock, Engine
    const float indY = dialCy + (ShouldShowOdometer(odoDist) ? 86.0f : 66.0f) * scale;

    if (Config::ShowLights())
    {
        DrawHeadlightIndicator(pDevice, dialCx - 32.0f * scale, indY, 4.5f * scale, (pVeh->bLightsOn != 0));
    }

    const DWORD lockCol = isLocked ? D3DCOLOR_ARGB(255, 74, 222, 128) : D3DCOLOR_ARGB(255, 248, 113, 113);
    DrawVectorLock(pDevice, dialCx, indY, 13.0f * scale, isLocked, lockCol, D3DCOLOR_ARGB(255, 255, 255, 255));

    if (Config::ShowHealth())
    {
        DrawEngineIndicator(pDevice, dialCx + 32.0f * scale, indY, 4.5f * scale, (pVeh->bEngineOn != 0));
    }
}

void Speedometer::RenderLimeArcCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                      int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    // Exact 1:1 implementation of SVG viewBox="0 0 200 175" Lime Open-Arc Speedo
    const float u = 1.15f * scale;
    const float clusterW = 200.0f * u;
    const float clusterH = 175.0f * u;
    const float clusterX = screenW - (Config::GetOffsetX() * scale) - clusterW;
    const float clusterY = screenH - (Config::GetOffsetY() * scale) - clusterH;

    constexpr DWORD COL_LIME       = D3DCOLOR_ARGB(255, 182, 255, 46);  // #b6ff2e (--lime)
    constexpr DWORD COL_LIME_TRACK = D3DCOLOR_ARGB(140, 74, 107, 18);   // #4a6b12 @ 0.55 opacity (--lime-dim)
    constexpr DWORD COL_MUTED_LBL  = D3DCOLOR_ARGB(255, 154, 163, 178); // #9aa3b2 (--muted)
    constexpr DWORD COL_BAR_BG     = D3DCOLOR_ARGB(140, 0, 0, 0);       // rgba(0,0,0,.55)
    constexpr DWORD COL_BAR_BORDER = D3DCOLOR_ARGB(153, 255, 255, 255); // rgba(255,255,255,.6)

    if (Config::ShowBackground())
    {
        DrawRoundedRect(pDevice, clusterX, clusterY, clusterW, clusterH, 12.0f * scale, COL_BG);
        DrawBorderRect(pDevice, clusterX, clusterY, clusterW, clusterH, 1.0f, COL_LINE);
        DrawFilledRect(pDevice, clusterX + 18.0f * scale, clusterY, clusterW - 36.0f * scale, 2.0f * scale, COL_LIME);
    }

    const float cx = clusterX + 100.0f * u;
    const float cy = clusterY + 100.0f * u;
    const float R = 80.0f * u;
    const float strokeW = 9.0f * u;
    const float kPi = 3.14159265f;

    // 240 degree open arc: starts at 150 deg (bottom-left), sweeps 240 deg clockwise to 390 deg (bottom-right)
    const float startRad = 150.0f * (kPi / 180.0f);
    const float sweepRad = 240.0f * (kPi / 180.0f);
    const float endRad   = startRad + sweepRad;

    // Non-overlapping round linecap helper (stroke-linecap: round) so semi-transparent arcs have no alpha seam
    auto drawSemicircleCap = [&](float capCx, float capCy, float capR, float aStart, float aEnd, DWORD col) {
        if (capR <= 0.0f) return;
        constexpr int capSegs = 12;
        SpeedoVertex2D fan[capSegs + 2];
        fan[0] = { capCx, capCy, 0.0f, 1.0f, col };
        for (int i = 0; i <= capSegs; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(capSegs);
            float th = aStart + (aEnd - aStart) * t;
            fan[i + 1] = { capCx + cosf(th) * capR, capCy + sinf(th) * capR, 0.0f, 1.0f, col };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_SPEEDO2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, capSegs, fan, sizeof(SpeedoVertex2D));
    };

    auto drawArcWithRoundCaps = [&](float radius, float thick, float a0, float a1, DWORD col, int segs) {
        if (a1 <= a0 || thick <= 0.0f) return;
        DrawArc(pDevice, cx, cy, radius, thick, a0, a1, col, segs);
        const float capR = thick * 0.5f;
        drawSemicircleCap(cx + cosf(a0) * radius, cy + sinf(a0) * radius, capR, a0 - kPi, a0, col);
        drawSemicircleCap(cx + cosf(a1) * radius, cy + sinf(a1) * radius, capR, a1, a1 + kPi, col);
    };

    // 1. Background Track (.track: stroke var(--lime-dim), stroke-width 9, round caps, opacity .55)
    drawArcWithRoundCaps(R, strokeW, startRad, endRad, COL_LIME_TRACK, 64);

    // 2. Active Fill Arc (.fill: stroke var(--lime), stroke-width 9, round caps + drop-shadow(0 0 8px rgba(182,255,46,.35)))
    const bool isMph = (Config::GetUnit() != 0);
    const float maxSpeed = isMph ? 160.0f : 240.0f;
    const float dispSpeed = isMph ? (s_smoothedSpeed * 0.621371f) : s_smoothedSpeed;
    const float fillRatio = std::clamp(dispSpeed / maxSpeed, 0.0f, 1.0f);

    if (fillRatio > 0.002f)
    {
        const float fillEndRad = startRad + sweepRad * fillRatio;
        // Soft outer lime glow matching filter: drop-shadow(0 0 8px rgba(182,255,46,.35))
        drawArcWithRoundCaps(R, strokeW + 9.0f * u, startRad, fillEndRad, D3DCOLOR_ARGB(26, 182, 255, 46), 48);
        drawArcWithRoundCaps(R, strokeW + 4.5f * u, startRad, fillEndRad, D3DCOLOR_ARGB(54, 182, 255, 46), 48);
        // Main crisp lime fill arc
        drawArcWithRoundCaps(R, strokeW, startRad, fillEndRad, COL_LIME, 64);
    }

    // 3. 25 Radial Ticks (i = 0..24, major every 4th: r1 = 64/68, r2 = 74)
    for (int i = 0; i <= 24; ++i)
    {
        const float a = (150.0f + 240.0f * (static_cast<float>(i) / 24.0f)) * (kPi / 180.0f);
        const bool major = (i % 4 == 0);
        const float r1 = (major ? 64.0f : 68.0f) * u;
        const float r2 = 74.0f * u;
        const float thick = (major ? 2.0f : 1.2f) * u;
        const DWORD col = major ? D3DCOLOR_ARGB(255, 255, 255, 255) : D3DCOLOR_ARGB(140, 255, 255, 255);
        DrawRadialTick(pDevice, cx, cy, r1, r2, a, thick, col);
    }

    // 4. Center Speed Number (.num: x=100, y=106, font-size 50px, weight 800, #fff)
    char spdBuf[16];
    sprintf_s(spdBuf, "%d", intSpeed);
    DrawTextWithShadow(s_pFontSpeed, spdBuf,
                       clusterX + 35.0f * u, clusterY + 62.0f * u, 130.0f * u, 48.0f * u,
                       D3DCOLOR_ARGB(255, 255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 5. Unit Label (.unit: x=100, y=124, font-size 11px, weight 700, var(--lime))
    const char* unitStr = isMph ? "M P H" : "K M / H";
    DrawTextWithShadow(s_pFontUnit, unitStr,
                       clusterX + 50.0f * u, clusterY + 112.0f * u, 100.0f * u, 16.0f * u,
                       COL_LIME, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // 6. Bottom Row Inside the Gap
    // Gear (.gear: x=100, y=158, font-size 13px, weight 800, #fff; 'N' at 0)
    if (Config::ShowGear())
    {
        const std::string gearDisp = (gearStr == "P") ? "N" : gearStr;
        const DWORD gearCol = (gearDisp == "R") ? COL_RED : D3DCOLOR_ARGB(255, 255, 255, 255);
        DrawTextWithShadow(s_pFontGear, gearDisp.c_str(),
                           clusterX + 80.0f * u, clusterY + 143.0f * u, 40.0f * u, 20.0f * u,
                           gearCol, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Left: FUEL label (x=48, y=162) & bar (x=30, y=165, w=36, h=5, rx=2)
    if (ShouldShowFuel())
    {
        const bool isLowFuel = (fuelInt <= 20);
        const DWORD barCol = isLowFuel ? D3DCOLOR_ARGB(255, 255, 96, 44) : COL_LIME;

        DrawTextWithShadow(s_pFontSmall, "FUEL",
                           clusterX + 24.0f * u, clusterY + 149.0f * u, 48.0f * u, 14.0f * u,
                           isLowFuel ? barCol : COL_MUTED_LBL, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        const float bx = clusterX + 30.0f * u;
        const float by = clusterY + 165.0f * u;
        const float bw = 36.0f * u;
        const float bh = 5.0f * u;
        const float rx = 2.0f * u;

        DrawRoundedRect(pDevice, bx, by, bw, bh, rx, COL_BAR_BG);
        DrawBorderRect(pDevice, bx, by, bw, bh, 1.0f, COL_BAR_BORDER);
        if (fuelPct > 0.01f)
        {
            DrawRoundedRect(pDevice, bx, by, bw * fuelPct, bh, rx, barCol);
        }

        if (Config::ShowFuelBar() || isLowFuel)
        {
            char fuelStr[16];
            sprintf_s(fuelStr, "%d%%", fuelInt);
            DrawTextWithShadow(s_pFontSmall, fuelStr,
                               bx - 36.0f * u, clusterY + 157.0f * u, 32.0f * u, 15.0f * u,
                               barCol, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    // Right: ENG label (x=152, y=162) & bar (x=134, y=165, w=36, h=5, rx=2)
    if (Config::ShowHealth())
    {
        DrawTextWithShadow(s_pFontSmall, "ENG",
                           clusterX + 128.0f * u, clusterY + 149.0f * u, 48.0f * u, 14.0f * u,
                           COL_MUTED_LBL, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        const float bx = clusterX + 134.0f * u;
        const float by = clusterY + 165.0f * u;
        const float bw = 36.0f * u;
        const float bh = 5.0f * u;
        const float rx = 2.0f * u;

        DrawRoundedRect(pDevice, bx, by, bw, bh, rx, COL_BAR_BG);
        DrawBorderRect(pDevice, bx, by, bw, bh, 1.0f, COL_BAR_BORDER);
        if (hpPct > 0.01f)
        {
            DrawRoundedRect(pDevice, bx, by, bw * hpPct, bh, rx, COL_LIME);
        }
    }
}

void Speedometer::RenderMinimalArcCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                          int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    (void)gearStr;
    (void)hpInt;
    (void)hpPct;

    // Exact 1:1 implementation of Minimal Speedo SVG (viewBox="0 0 300 275", center at (150, 140))
    // Multiply every length and font size by one uniform scale S so the entire HUD scales together.
    const float S = kMinimalSvgScale * scale;

    // Active SVG content spans x = 30..292 (width 262), y = 20..265 (height 245)
    const float clusterW = 262.0f * S;
    const float clusterH = 248.0f * S;
    const float svgOriginX = (screenW - (Config::GetOffsetX() * scale) - clusterW) - 30.0f * S;
    const float svgOriginY = (screenH - (Config::GetOffsetY() * scale) - clusterH) - 18.0f * S;

    const float cx = svgOriginX + 150.0f * S;
    const float cy = svgOriginY + 140.0f * S;
    const float kPi = 3.14159265f;
    const float deg2Rad = kPi / 180.0f;

    if (Config::ShowBackground())
    {
        const float bx = svgOriginX + 26.0f * S;
        const float by = svgOriginY + 16.0f * S;
        DrawRoundedRect(pDevice, bx, by, clusterW + 8.0f * S, clusterH + 4.0f * S, 14.0f * scale, COL_BG);
        DrawBorderRect(pDevice, bx, by, clusterW + 8.0f * S, clusterH + 4.0f * S, 1.0f, COL_LINE);
    }

    // 1. Subtle inner radial shadow behind center readout (kept strictly inside r=94 so it never extends past the arc on the left)
    DrawSectorWedge(pDevice, cx, cy + 6.0f * S, 94.0f * S, 0.0f, 2.0f * kPi,
                    D3DCOLOR_ARGB(68, 0, 0, 0), D3DCOLOR_ARGB(0, 0, 0, 0), 40);

    // Non-overlapping round linecap helper (stroke-linecap: round)
    auto drawSemicircleCap = [&](float capCx, float capCy, float capR, float aStart, float aEnd, DWORD col) {
        if (capR <= 0.0f) return;
        constexpr int capSegs = 12;
        SpeedoVertex2D fan[capSegs + 2];
        fan[0] = { capCx, capCy, 0.0f, 1.0f, col };
        for (int i = 0; i <= capSegs; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(capSegs);
            float th = aStart + (aEnd - aStart) * t;
            fan[i + 1] = { capCx + cosf(th) * capR, capCy + sinf(th) * capR, 0.0f, 1.0f, col };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_SPEEDO2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, capSegs, fan, sizeof(SpeedoVertex2D));
    };

    auto drawArcWithRoundCaps = [&](float radius, float thick, float a0, float a1, DWORD col, int segs) {
        if (a1 <= a0 || thick <= 0.0f) return;
        DrawArc(pDevice, cx, cy, radius, thick, a0, a1, col, segs);
        const float capR = thick * 0.5f;
        drawSemicircleCap(cx + cosf(a0) * radius, cy + sinf(a0) * radius, capR, a0 - kPi, a0, col);
        drawSemicircleCap(cx + cosf(a1) * radius, cy + sinf(a1) * radius, capR, a1, a1 + kPi, col);
    };

    // Exact SVG baseline & CSS letter-spacing text helpers
    auto measureTrackedText = [](ID3DXFont* pFont, const char* text, float trackingPx) -> float {
        if (!pFont || !text || !text[0]) return 0.0f;
        float totalW = 0.0f;
        int len = static_cast<int>(strlen(text));
        for (int i = 0; i < len; ++i)
        {
            char ch[2] = { text[i], '\0' };
            RECT rc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, ch, 1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOCLIP, 0);
            totalW += static_cast<float>(rc.right - rc.left);
            if (i + 1 < len)
                totalW += trackingPx;
        }
        return totalW;
    };

    auto drawTrackedTextAtBaseline = [](ID3DXFont* pFont, const char* text, float startX, float baselineY, float trackingPx, DWORD color) -> float {
        if (!pFont || !text || !text[0]) return startX;
        TEXTMETRICA tm = {};
        pFont->GetTextMetricsA(&tm);
        const LONG topY = static_cast<LONG>(roundf(baselineY)) - tm.tmAscent;
        float curX = startX;
        int len = static_cast<int>(strlen(text));
        for (int i = 0; i < len; ++i)
        {
            char ch[2] = { text[i], '\0' };
            RECT rc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, ch, 1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOCLIP, 0);
            float cw = static_cast<float>(rc.right - rc.left);
            RECT drawRc = {
                static_cast<LONG>(roundf(curX)),
                topY,
                static_cast<LONG>(roundf(curX + cw + 12.0f)),
                topY + tm.tmHeight + 8
            };
            pFont->DrawTextA(nullptr, ch, 1, &drawRc, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP, color);
            curX += cw + trackingPx;
        }
        return curX;
    };

    auto drawTrackedTextCenteredBaseline = [&](ID3DXFont* pFont, const char* text, float centerX, float baselineY, float trackingPx, DWORD color) {
        if (!pFont || !text || !text[0]) return;
        if (fabsf(trackingPx) < 0.05f)
        {
            TEXTMETRICA tm = {};
            pFont->GetTextMetricsA(&tm);
            const LONG topY = static_cast<LONG>(roundf(baselineY)) - tm.tmAscent;
            RECT rc = {
                static_cast<LONG>(roundf(centerX - 120.0f * S)),
                topY,
                static_cast<LONG>(roundf(centerX + 120.0f * S)),
                topY + tm.tmHeight + 8
            };
            pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOCLIP, color);
            return;
        }
        float totalW = measureTrackedText(pFont, text, trackingPx);
        drawTrackedTextAtBaseline(pFont, text, centerX - totalW * 0.5f, baselineY, trackingPx, color);
    };

    // ARC: start angle = 169 deg (sweet spot between 165 and 175), end angle = 315 deg
    const float startDeg = 169.0f;
    const float endDeg   = 315.0f;
    const float sweepDeg = endDeg - startDeg;
    const float startRad = startDeg * deg2Rad;
    const float endRad   = endDeg * deg2Rad;

    // 2. Dark Band (r = 101, width = 30, round caps, rgba(6,8,12,.42))
    drawArcWithRoundCaps(101.0f * S, 30.0f * S, (startDeg + 3.0f) * deg2Rad, (endDeg - 3.0f) * deg2Rad, D3DCOLOR_ARGB(107, 6, 8, 12), 56);

    // 3. Thin Track (r = 118, width = 1.5, white @ 14%, round caps)
    drawArcWithRoundCaps(118.0f * S, 1.5f * S, startRad, endRad, D3DCOLOR_ARGB(36, 255, 255, 255), 56);

    // 4. 46 Gradient Ticks (i = 0..45, every 9th major: minor 98->108, major 94->108, width 2.2, round caps)
    auto getGradColor = [](float p) -> DWORD {
        const float stops[3][3] = {
            { 34.0f,  211.0f, 238.0f }, // cyan(34,211,238)
            { 167.0f, 139.0f, 250.0f }, // violet(167,139,250)
            { 244.0f, 114.0f, 182.0f }  // pink(244,114,182)
        };
        float s = std::clamp(p, 0.0f, 1.0f) * 2.0f;
        int idx = (s >= 1.0f) ? 1 : 0;
        float f = s - static_cast<float>(idx);
        int r = static_cast<int>(roundf(stops[idx][0] + (stops[idx + 1][0] - stops[idx][0]) * f));
        int g = static_cast<int>(roundf(stops[idx][1] + (stops[idx + 1][1] - stops[idx][1]) * f));
        int b = static_cast<int>(roundf(stops[idx][2] + (stops[idx + 1][2] - stops[idx][2]) * f));
        return D3DCOLOR_ARGB(255, r, g, b);
    };

    const bool isMph = (Config::GetUnit() != 0);
    const float maxSpeed = isMph ? 160.0f : 240.0f;
    const float dispSpeed = isMph ? (s_smoothedSpeed * 0.621371f) : s_smoothedSpeed;
    const float speedRatio = std::clamp(dispSpeed / maxSpeed, 0.0f, 1.0f);

    constexpr int N = 45;
    for (int i = 0; i <= N; ++i)
    {
        const float p = static_cast<float>(i) / static_cast<float>(N);
        const float ang = (startDeg + sweepDeg * p) * deg2Rad;
        const bool major = (i % 9 == 0);
        const float r1 = (major ? 94.0f : 98.0f) * S;
        const float r2 = 108.0f * S;
        const float thick = 2.2f * S;
        const float capR  = thick * 0.5f;
        const bool lit = (p <= speedRatio + 0.0001f);
        const DWORD col = lit ? getGradColor(p) : D3DCOLOR_ARGB(46, 255, 255, 255); // unlit = white @ 18%
        DrawRadialTick(pDevice, cx, cy, r1, r2, ang, thick, col);
        // Round caps at r1 (inward) and r2 (outward)
        drawSemicircleCap(cx + cosf(ang) * r1, cy + sinf(ang) * r1, capR, ang + kPi * 0.5f, ang + kPi * 1.5f, col);
        drawSemicircleCap(cx + cosf(ang) * r2, cy + sinf(ang) * r2, capR, ang - kPi * 0.5f, ang + kPi * 0.5f, col);
    }

    // 5. Speed Number: font-size 58, weight 200 (LIGHT), letter-spacing -0.02em, x=150, baseline y=152, white
    char spdBuf[16];
    sprintf_s(spdBuf, "%d", intSpeed);
    ID3DXFont* pNumFont = s_pFontMinNum ? s_pFontMinNum : (s_pFontSpeedLight ? s_pFontSpeedLight : s_pFontSpeed);
    drawTrackedTextCenteredBaseline(pNumFont, spdBuf,
                                    svgOriginX + 150.0f * S,
                                    svgOriginY + 152.0f * S,
                                    -0.02f * 58.0f * S,
                                    D3DCOLOR_ARGB(255, 255, 255, 255));

    // 6. "KM/H": font-size 10, weight 600, letter-spacing 0.42em, x=150, baseline y=178, white @ 65%
    const char* unitStr = isMph ? "MPH" : "KM/H";
    ID3DXFont* pUnitFont = s_pFontMinUnit ? s_pFontMinUnit : s_pFontSmall;
    drawTrackedTextCenteredBaseline(pUnitFont, unitStr,
                                    svgOriginX + 150.0f * S,
                                    svgOriginY + 178.0f * S,
                                    0.42f * 10.0f * S,
                                    D3DCOLOR_ARGB(166, 255, 255, 255));

    // 7. Odometer Pill: x 88-212 (w=124), y 189-209 (h=20), radius 10, rgba(6,8,12,.45)
    //    text 12px weight 600, letter-spacing 0.14em, baseline y=203, 6 digits, leading zeros white@28%, active white@85%, "KM" 8px white@50%
    if (ShouldShowOdometer(odoDist))
    {
        const float pillX = svgOriginX + 88.0f * S;
        const float pillY = svgOriginY + 189.0f * S;
        const float pillW = 124.0f * S;
        const float pillH = 20.0f * S;
        DrawRoundedRect(pDevice, pillX, pillY, pillW, pillH, 10.0f * S, D3DCOLOR_ARGB(115, 6, 8, 12));

        float dist = isMph ? (odoDist * 0.621371f) : odoDist;
        int wholeKm = static_cast<int>(floorf(std::max(0.0f, dist)));
        char wholeStr[16];
        sprintf_s(wholeStr, "%06d", wholeKm);
        int len = static_cast<int>(strlen(wholeStr));
        int leadCount = 0;
        while (leadCount < len - 1 && wholeStr[leadCount] == '0')
            ++leadCount;

        std::string leadZeros(wholeStr, leadCount);
        std::string sigDigits(wholeStr + leadCount);
        const char* odoUnit = isMph ? "MI" : "KM";

        ID3DXFont* pOdoFont  = s_pFontMinOdo  ? s_pFontMinOdo  : s_pFontOdo;
        ID3DXFont* pTinyFont = s_pFontMinTiny ? s_pFontMinTiny : s_pFontSmall;
        if (pOdoFont && pTinyFont)
        {
            const float odoTrack  = 0.14f * 12.0f * S;
            const float unitTrack = 0.30f * 8.0f  * S;
            const float dxUnit    = 4.0f * S; // <tspan class="u" dx="4">KM</tspan>

            const float wDigits = measureTrackedText(pOdoFont, wholeStr, odoTrack);
            const float wUnit   = measureTrackedText(pTinyFont, odoUnit, unitTrack);
            const float totalW  = wDigits + dxUnit + wUnit;
            const float odoBaseY = svgOriginY + 203.0f * S;

            float curX = (svgOriginX + 150.0f * S) - totalW * 0.5f;
            if (!leadZeros.empty())
            {
                curX = drawTrackedTextAtBaseline(pOdoFont, leadZeros.c_str(), curX, odoBaseY, odoTrack, D3DCOLOR_ARGB(71, 255, 255, 255));
            }
            curX = drawTrackedTextAtBaseline(pOdoFont, sigDigits.c_str(), curX, odoBaseY, odoTrack, D3DCOLOR_ARGB(217, 255, 255, 255));
            // Subtract trailing odoTrack from last digit before adding dx=4
            curX = (curX - odoTrack) + dxUnit;
            drawTrackedTextAtBaseline(pTinyFont, odoUnit, curX, odoBaseY, unitTrack, D3DCOLOR_ARGB(128, 255, 255, 255));
        }
    }

    // 8. Right-Side Vertical Bars: HP Bar + Optional / Low-Fuel GAS Bar (same sleek design)
    const bool showHpBar  = Config::ShowHealth();
    const bool isLowFuel  = (fuelInt <= 20);
    const bool showGasBar = ShouldShowFuel() && (Config::ShowFuelBar() || isLowFuel);

    const float barTop = svgOriginY + 112.0f * S;
    const float barH   = 84.0f * S;
    const float barW   = 5.0f * S;
    const float barRx  = barW * 0.5f;
    ID3DXFont* pBarLabFont = s_pFontMinTiny ? s_pFontMinTiny : s_pFontSmall;
    ID3DXFont* pBarValFont = s_pFontMinUnit ? s_pFontMinUnit : s_pFontOdo;

    if (showHpBar)
    {
        // Keep HP anchored cleanly at x=248 when fuel is active so low-fuel GAS bar appears beside it without jumping
        const float hbCx = svgOriginX + (ShouldShowFuel() ? 248.0f : 262.0f) * S;
        const float hbX  = hbCx - barW * 0.5f;

        // Track: fill="rgba(255,255,255,.14)"
        DrawRoundedRect(pDevice, hbX, barTop, barW, barH, barRx, D3DCOLOR_ARGB(36, 255, 255, 255));

        const float rawCarHp = std::clamp(pVeh->m_fHealth, 0.0f, 1000.0f);
        const int hpDispPct = static_cast<int>(roundf(rawCarHp / 10.0f));
        const bool isCritBlink = (rawCarHp <= 250.0f) && ((GetTickCount() / 400) % 2 == 1);
        const int hpAlpha = isCritBlink ? 64 : 255;

        const DWORD hpCol = (hpDispPct > 60) ? D3DCOLOR_ARGB(hpAlpha, 74, 222, 128) :
                            ((hpDispPct > 30) ? D3DCOLOR_ARGB(hpAlpha, 251, 191, 36) : D3DCOLOR_ARGB(hpAlpha, 248, 113, 113));
        const DWORD hpGlow = (hpDispPct > 60) ? D3DCOLOR_ARGB(hpAlpha / 5, 74, 222, 128) :
                             ((hpDispPct > 30) ? D3DCOLOR_ARGB(hpAlpha / 5, 251, 191, 36) : D3DCOLOR_ARGB(hpAlpha / 5, 248, 113, 113));

        const float fillH = std::max(barW, barH * (rawCarHp / 1000.0f));
        const float fillY = barTop + barH - fillH;

        DrawRoundedRect(pDevice, hbX - 1.8f * S, fillY - 1.8f * S, barW + 3.6f * S, fillH + 3.6f * S, barRx + 1.8f * S, hpGlow);
        DrawRoundedRect(pDevice, hbX, fillY, barW, fillH, barRx, hpCol);

        drawTrackedTextCenteredBaseline(pBarLabFont, "HP",
                                        hbCx,
                                        svgOriginY + 104.0f * S,
                                        0.20f * 8.0f * S,
                                        D3DCOLOR_ARGB(153, 255, 255, 255));

        char hpValBuf[16];
        sprintf_s(hpValBuf, "%d%%", hpDispPct);
        drawTrackedTextCenteredBaseline(pBarValFont, hpValBuf,
                                        hbCx,
                                        svgOriginY + 210.0f * S,
                                        0.0f,
                                        D3DCOLOR_ARGB(255, 255, 255, 255));
    }

    if (showGasBar)
    {
        const float gbCx = svgOriginX + (showHpBar ? 282.0f : 262.0f) * S;
        const float gbX  = gbCx - barW * 0.5f;

        // Track: fill="rgba(255,255,255,.14)" (tinted subtle warm red when low fuel)
        DrawRoundedRect(pDevice, gbX, barTop, barW, barH, barRx,
                        isLowFuel ? D3DCOLOR_ARGB(52, 255, 96, 44) : D3DCOLOR_ARGB(36, 255, 255, 255));

        const bool isGasBlink = (fuelInt <= 15) && ((GetTickCount() / 400) % 2 == 1);
        const int gasAlpha = isGasBlink ? 72 : 255;

        const DWORD gasCol = (fuelInt > 40) ? D3DCOLOR_ARGB(gasAlpha, 251, 191, 36) :
                             ((fuelInt > 20) ? D3DCOLOR_ARGB(gasAlpha, 251, 146, 60) :
                              ((fuelInt > 10) ? D3DCOLOR_ARGB(gasAlpha, 255, 96, 44) : D3DCOLOR_ARGB(gasAlpha, 255, 59, 48)));
        const DWORD gasGlow = (fuelInt > 40) ? D3DCOLOR_ARGB(gasAlpha / 5, 251, 191, 36) :
                              ((fuelInt > 20) ? D3DCOLOR_ARGB(gasAlpha / 5, 251, 146, 60) :
                               D3DCOLOR_ARGB(gasAlpha / 4, 255, 86, 44));

        const float gasFillH = (fuelPct > 0.005f) ? std::max(barW, barH * std::clamp(fuelPct, 0.0f, 1.0f)) : 0.0f;
        if (gasFillH > 0.0f)
        {
            const float gasFillY = barTop + barH - gasFillH;
            DrawRoundedRect(pDevice, gbX - 1.8f * S, gasFillY - 1.8f * S, barW + 3.6f * S, gasFillH + 3.6f * S, barRx + 1.8f * S, gasGlow);
            DrawRoundedRect(pDevice, gbX, gasFillY, barW, gasFillH, barRx, gasCol);
        }

        const DWORD gasLabCol = isLowFuel ? D3DCOLOR_ARGB(gasAlpha, 255, 102, 46) : D3DCOLOR_ARGB(153, 255, 255, 255);
        drawTrackedTextCenteredBaseline(pBarLabFont, "GAS",
                                        gbCx,
                                        svgOriginY + 104.0f * S,
                                        0.20f * 8.0f * S,
                                        gasLabCol);

        char gasValBuf[16];
        sprintf_s(gasValBuf, "%d%%", fuelInt);
        const DWORD gasValCol = isLowFuel ? gasCol : D3DCOLOR_ARGB(255, 255, 255, 255);
        drawTrackedTextCenteredBaseline(pBarValFont, gasValBuf,
                                        gbCx,
                                        svgOriginY + 210.0f * S,
                                        0.0f,
                                        gasValCol);
    }

    // 9. ICONS (center y=240): fuel x=105, engine x=135, lights x=165, lock x=195; stroke 1.6; dot at y=257, r=2.4
    auto drawSeg = [&](float x1, float y1, float x2, float y2, float thick, DWORD col) {
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        float nx = (-dy / len) * (thick * 0.5f);
        float ny = ( dx / len) * (thick * 0.5f);
        SpeedoVertex2D v[4] = {
            { x1 - nx, y1 - ny, 0.0f, 1.0f, col },
            { x1 + nx, y1 + ny, 0.0f, 1.0f, col },
            { x2 - nx, y2 - ny, 0.0f, 1.0f, col },
            { x2 + nx, y2 + ny, 0.0f, 1.0f, col }
        };
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_SPEEDO2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(SpeedoVertex2D));
    };

    const float iconY = svgOriginY + 240.0f * S;
    const float strokeIc = 1.6f * S;
    const float dotY = svgOriginY + 257.0f * S;
    const float dotR = 2.4f * S;
    constexpr DWORD COL_IC_OFF  = D3DCOLOR_ARGB(77, 255, 255, 255);  // rgba(255,255,255,.30)
    constexpr DWORD COL_DOT_OFF = D3DCOLOR_ARGB(46, 255, 255, 255);  // rgba(255,255,255,.18)

    // 9a. Fuel Icon (x = 105, y = 240)
    if (ShouldShowFuel())
    {
        const float ix = svgOriginX + 105.0f * S;
        const bool isLowBlink = (fuelInt <= 15) && ((GetTickCount() / 400) % 2 == 1);
        const int alphaF = isLowBlink ? 64 : 255;
        const DWORD fuelCol = (fuelInt > 40) ? D3DCOLOR_ARGB(alphaF, 251, 191, 36) :
                              ((fuelInt > 20) ? D3DCOLOR_ARGB(alphaF, 251, 146, 60) : D3DCOLOR_ARGB(alphaF, 255, 86, 44));
        const DWORD baseCol = isLowBlink ? D3DCOLOR_ARGB(20, 255, 255, 255) : COL_IC_OFF;

        auto drawFuelPath = [&](DWORD col, float clipTopLocalY) {
            auto segClipped = [&](float lx1, float ly1, float lx2, float ly2) {
                if (ly1 < clipTopLocalY && ly2 < clipTopLocalY) return;
                if (fabsf(ly2 - ly1) > 0.001f)
                {
                    if (ly1 < clipTopLocalY)
                    {
                        float t = (clipTopLocalY - ly1) / (ly2 - ly1);
                        lx1 += (lx2 - lx1) * t;
                        ly1 = clipTopLocalY;
                    }
                    else if (ly2 < clipTopLocalY)
                    {
                        float t = (clipTopLocalY - ly2) / (ly1 - ly2);
                        lx2 += (lx1 - lx2) * t;
                        ly2 = clipTopLocalY;
                    }
                }
                drawSeg(ix + lx1 * S, iconY + ly1 * S, ix + lx2 * S, iconY + ly2 * S, strokeIc, col);
            };
            // Pump body: M-6 -8 h8 v16 h-8 z
            segClipped(-6, -8,  2, -8);
            segClipped( 2, -8,  2,  8);
            segClipped( 2,  8, -6,  8);
            segClipped(-6,  8, -6, -8);
            // Window: M-4 -5 h4 v4 h-4 z
            segClipped(-4, -5,  0, -5);
            segClipped( 0, -5,  0, -1);
            segClipped( 0, -1, -4, -1);
            segClipped(-4, -1, -4, -5);
            // Hose: M2 -3 l3 2 v7 a1.5 1.5 0 0 0 3 0 v-8 l-3 -3
            segClipped( 2, -3,  5, -1);
            segClipped( 5, -1,  5,  6);
            segClipped( 5,  6,  8,  6);
            segClipped( 8,  6,  8, -2);
            segClipped( 8, -2,  5, -5);
        };

        drawFuelPath(baseCol, -20.0f);
        if (fuelPct > 0.01f)
        {
            float clipY = 10.0f - 20.0f * std::clamp(fuelPct, 0.0f, 1.0f);
            drawFuelPath(fuelCol, clipY);
        }
        DrawFilledCircle(pDevice, ix, dotY, dotR, (fuelInt > 0) ? fuelCol : COL_DOT_OFF, 14);
    }

    // 9b. Engine Icon (x = 135, y = 240, --col: #4ade80)
    if (Config::ShowHealth())
    {
        const float ix = svgOriginX + 135.0f * S;
        const bool engOn = (pVeh->bEngineOn != 0) || (intSpeed > 3);
        const DWORD col = engOn ? D3DCOLOR_ARGB(255, 74, 222, 128) : COL_IC_OFF;
        const DWORD dotCol = engOn ? D3DCOLOR_ARGB(255, 74, 222, 128) : COL_DOT_OFF;

        // M-7 -3 h3 l2 -3 h6 l2 3 h3 v7 h-3 v2 h-3 l-2 2 h-5 l-2 -2 h-3 z
        const float pts[13][2] = {
            {-7, -3}, {-4, -3}, {-2, -6}, {4, -6}, {6, -3}, {9, -3},
            {9, 4}, {6, 4}, {6, 6}, {3, 6}, {1, 8}, {-4, 8}, {-6, 6}
        };
        for (int i = 0; i < 12; ++i)
            drawSeg(ix + pts[i][0] * S, iconY + pts[i][1] * S, ix + pts[i + 1][0] * S, iconY + pts[i + 1][1] * S, strokeIc, col);
        drawSeg(ix - 6.0f * S, iconY + 6.0f * S, ix - 7.0f * S, iconY + 6.0f * S, strokeIc, col);
        drawSeg(ix - 7.0f * S, iconY + 6.0f * S, ix - 7.0f * S, iconY - 3.0f * S, strokeIc, col);
        // M-9 -1 v5  &  M10 -1 v5
        drawSeg(ix - 9.0f * S, iconY - 1.0f * S, ix - 9.0f * S, iconY + 4.0f * S, strokeIc, col);
        drawSeg(ix + 10.0f * S, iconY - 1.0f * S, ix + 10.0f * S, iconY + 4.0f * S, strokeIc, col);

        DrawFilledCircle(pDevice, ix, dotY, dotR, dotCol, 14);
    }

    // 9c. Lights Icon (x = 165, y = 240, --col: #22d3ee)
    if (Config::ShowLights())
    {
        const float ix = svgOriginX + 165.0f * S;
        const bool litOn = (pVeh->bLightsOn != 0);
        const DWORD col = litOn ? D3DCOLOR_ARGB(255, 34, 211, 238) : COL_IC_OFF;
        const DWORD dotCol = litOn ? D3DCOLOR_ARGB(255, 34, 211, 238) : COL_DOT_OFF;

        // M-8 -6 c7 0 10 3 10 6 s-3 6 -10 6 z
        drawSeg(ix - 8.0f * S, iconY - 6.0f * S, ix - 8.0f * S, iconY + 6.0f * S, strokeIc, col);
        const float curvePts[7][2] = {
            {-8.0f, -6.0f}, {-3.5f, -5.5f}, {0.0f, -3.5f}, {2.0f, 0.0f},
            {0.0f, 3.5f}, {-3.5f, 5.5f}, {-8.0f, 6.0f}
        };
        for (int i = 0; i < 6; ++i)
            drawSeg(ix + curvePts[i][0] * S, iconY + curvePts[i][1] * S, ix + curvePts[i + 1][0] * S, iconY + curvePts[i + 1][1] * S, strokeIc, col);

        // M4 -5 h5, M4 -1 h5, M4 3 h5
        drawSeg(ix + 4.0f * S, iconY - 5.0f * S, ix + 9.0f * S, iconY - 5.0f * S, strokeIc, col);
        drawSeg(ix + 4.0f * S, iconY - 1.0f * S, ix + 9.0f * S, iconY - 1.0f * S, strokeIc, col);
        drawSeg(ix + 4.0f * S, iconY + 3.0f * S, ix + 9.0f * S, iconY + 3.0f * S, strokeIc, col);

        DrawFilledCircle(pDevice, ix, dotY, dotR, dotCol, 14);
    }

    // 9d. Lock Icon (x = 195, y = 240, --col: #a78bfa)
    {
        const float ix = svgOriginX + 195.0f * S;
        const DWORD col = isLocked ? D3DCOLOR_ARGB(255, 167, 139, 250) : COL_IC_OFF;
        const DWORD dotCol = isLocked ? D3DCOLOR_ARGB(255, 167, 139, 250) : COL_DOT_OFF;

        // M-6 -1 h12 v8 h-12 z
        drawSeg(ix - 6.0f * S, iconY - 1.0f * S, ix + 6.0f * S, iconY - 1.0f * S, strokeIc, col);
        drawSeg(ix + 6.0f * S, iconY - 1.0f * S, ix + 6.0f * S, iconY + 7.0f * S, strokeIc, col);
        drawSeg(ix + 6.0f * S, iconY + 7.0f * S, ix - 6.0f * S, iconY + 7.0f * S, strokeIc, col);
        drawSeg(ix - 6.0f * S, iconY + 7.0f * S, ix - 6.0f * S, iconY - 1.0f * S, strokeIc, col);

        // M-4 -1 v-3 a4 4 0 0 1 8 0 v3
        drawSeg(ix - 4.0f * S, iconY - 1.0f * S, ix - 4.0f * S, iconY - 4.0f * S, strokeIc, col);
        drawSeg(ix + 4.0f * S, iconY - 1.0f * S, ix + 4.0f * S, iconY - 4.0f * S, strokeIc, col);
        DrawArc(pDevice, ix, iconY - 4.0f * S, 4.0f * S, strokeIc, kPi, 2.0f * kPi, col, 16);

        DrawFilledCircle(pDevice, ix, dotY, dotR, dotCol, 14);
    }
}

void Speedometer::RenderLinearStripCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                           int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    (void)gearStr;
    (void)hpInt;
    (void)fuelInt;

    // 1:1 implementation of Linear Strip SVG (viewBox="0 0 400 130"), clean floating (no background box)
    const float S = 0.68f * scale;
    const float clusterW = 396.0f * S;
    const float clusterH = 130.0f * S;
    const float ox = screenW - (Config::GetOffsetX() * scale) - clusterW;
    const float oy = screenH - (Config::GetOffsetY() * scale) - clusterH;

    // 1. Top-left KM/H micro-label + big ultra-light speed number (clean air above & below)
    if (s_pFontMinTiny)
    {
        DrawTextWithShadow(s_pFontMinTiny, "K M / H", ox + 10.0f * S, oy + 0.0f, 90.0f * S, 14.0f * S,
                           D3DCOLOR_ARGB(170, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }

    char spdBuf[16];
    sprintf_s(spdBuf, "%d", (std::max)(0, intSpeed));
    ID3DXFont* pNumFont = s_pFontStripNum ? s_pFontStripNum : (s_pFontSpeedLight ? s_pFontSpeedLight : s_pFontSpeed);
    if (pNumFont)
    {
        DrawTextWithShadow(pNumFont, spdBuf, ox + 8.0f * S, oy + 12.0f * S, 160.0f * S, 52.0f * S,
                           D3DCOLOR_ARGB(255, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }

    // 2. Top-right padded 6-digit odometer ("012000 KM")
    if (ShouldShowOdometer(odoDist) && s_pFontMinOdo)
    {
        const int km = (std::max)(0, static_cast<int>(odoDist));
        char fullBuf[24];
        sprintf_s(fullBuf, "%06d", km % 1000000);
        int firstNonZero = 5;
        for (int i = 0; i < 6; ++i)
        {
            if (fullBuf[i] != '0') { firstNonZero = i; break; }
        }
        std::string leadZeros(fullBuf, fullBuf + firstNonZero);
        std::string activeDigits(fullBuf + firstNonZero);
        std::string kmSuffix = " KM";

        auto measW = [](ID3DXFont* f, const std::string& s) -> float {
            if (!f || s.empty()) return 0.0f;
            RECT rc = { 0, 0, 0, 0 };
            f->DrawTextA(nullptr, s.c_str(), -1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOCLIP, 0);
            return static_cast<float>(rc.right - rc.left);
        };

        const float wLead = measW(s_pFontMinOdo, leadZeros);
        const float wAct  = measW(s_pFontMinOdo, activeDigits);
        const float wKm   = measW(s_pFontMinTiny ? s_pFontMinTiny : s_pFontMinOdo, kmSuffix);
        const float rightX = ox + 392.0f * S;
        const float odoY = oy + 10.0f * S;
        const float odoH = 20.0f * S;
        float curX = rightX - (wLead + wAct + wKm);

        if (!leadZeros.empty())
        {
            DrawTextWithShadow(s_pFontMinOdo, leadZeros.c_str(), curX, odoY, wLead + 6.0f, odoH,
                               D3DCOLOR_ARGB(95, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
            curX += wLead;
        }
        DrawTextWithShadow(s_pFontMinOdo, activeDigits.c_str(), curX, odoY, wAct + 6.0f, odoH,
                           D3DCOLOR_ARGB(245, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        curX += wAct;
        DrawTextWithShadow(s_pFontMinTiny ? s_pFontMinTiny : s_pFontMinOdo, kmSuffix.c_str(), curX, odoY + 1.0f * S, wKm + 8.0f, odoH,
                           D3DCOLOR_ARGB(135, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }

    // 3. 48 ascending segmented vertical bars (x = 8 + i*7.9, width = 5, height = 10..30, bottom at y = 84)
    constexpr int N = 48;
    const float maxSpeed = 240.0f;
    const float speedRatio = std::clamp(s_smoothedSpeed / maxSpeed, 0.0f, 1.0f);
    const int litCount = static_cast<int>(roundf(speedRatio * static_cast<float>(N)));

    const DWORD colCyan    = D3DCOLOR_ARGB(255, 34, 211, 238);  // #22d3ee
    const DWORD colHot     = D3DCOLOR_ARGB(255, 255, 90, 77);   // #ff5a4d
    const DWORD colCyanGlw = D3DCOLOR_ARGB(55, 34, 211, 238);
    const DWORD colHotGlw  = D3DCOLOR_ARGB(60, 255, 90, 77);
    const DWORD colUnlit   = D3DCOLOR_ARGB(38, 255, 255, 255);  // rgba(255,255,255,0.15)

    for (int i = 0; i < N; ++i)
    {
        const float frac = static_cast<float>(i) / static_cast<float>(N);
        const float h = (10.0f + frac * 20.0f) * S;
        const float bx = ox + (8.0f + static_cast<float>(i) * 7.9f) * S;
        const float by = oy + 84.0f * S - h;
        const float bw = 5.0f * S;
        const float br = 1.5f * S;
        const bool on = (i < litCount);
        const bool hot = (frac > 0.82f);

        if (on)
        {
            DrawRoundedRect(pDevice, bx - 1.2f * S, by - 1.2f * S, bw + 2.4f * S, h + 2.4f * S, br + 1.0f * S, hot ? colHotGlw : colCyanGlw);
            DrawRoundedRect(pDevice, bx, by, bw, h, br, hot ? colHot : colCyan);
        }
        else
        {
            DrawRoundedRect(pDevice, bx, by, bw, h, br, colUnlit);
        }
    }

    // 4. Scale labels underneath (0, 40, 80, 120, 160, 200, 240)
    if (s_pFontMinTiny)
    {
        const int marks[7] = { 0, 40, 80, 120, 160, 200, 240 };
        for (int v : marks)
        {
            const float idx = (static_cast<float>(v) / 240.0f) * static_cast<float>(N - 1);
            const float tx = ox + (10.5f + idx * 7.9f) * S;
            char mbuf[8];
            sprintf_s(mbuf, "%d", v);
            DrawTextWithShadow(s_pFontMinTiny, mbuf, tx - 18.0f * S, oy + 90.0f * S, 36.0f * S, 16.0f * S,
                               D3DCOLOR_ARGB(145, 255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        }
    }

    // 5. Thin horizontal FUEL + HP bars (bottom-left)
    const float barX = ox + 40.0f * S;
    const float barW = 152.0f * S;
    const float barH = 3.5f * S;
    const DWORD trackCol = D3DCOLOR_ARGB(42, 255, 255, 255);

    if (ShouldShowFuel())
    {
        const float fy = oy + 111.0f * S;
        if (s_pFontMinTiny)
        {
            DrawTextWithShadow(s_pFontMinTiny, "FUEL", ox + 8.0f * S, fy - 5.0f * S, 32.0f * S, 14.0f * S,
                               D3DCOLOR_ARGB(155, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        }
        const float fRatio = std::clamp(fuelPct, 0.0f, 1.0f);
        const DWORD fCol = (fRatio < 0.20f) ? D3DCOLOR_ARGB(255, 255, 176, 32) : colCyan;
        DrawRoundedRect(pDevice, barX, fy, barW, barH, barH * 0.5f, trackCol);
        if (fRatio > 0.005f)
            DrawRoundedRect(pDevice, barX, fy, (std::max)(barH, barW * fRatio), barH, barH * 0.5f, fCol);
    }

    if (Config::ShowHealth())
    {
        const float hy = oy + 122.0f * S;
        if (s_pFontMinTiny)
        {
            DrawTextWithShadow(s_pFontMinTiny, "HP", ox + 8.0f * S, hy - 5.0f * S, 32.0f * S, 14.0f * S,
                               D3DCOLOR_ARGB(155, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        }
        const float hRatio = std::clamp(hpPct, 0.0f, 1.0f);
        const DWORD hCol = (hRatio < 0.30f) ? colHot : D3DCOLOR_ARGB(255, 74, 222, 128);
        DrawRoundedRect(pDevice, barX, hy, barW, barH, barH * 0.5f, trackCol);
        if (hRatio > 0.005f)
            DrawRoundedRect(pDevice, barX, hy, (std::max)(barH, barW * hRatio), barH, barH * 0.5f, hCol);
    }

    // 6. Compact status indicators (bottom-right: Engine, Lights, Lock)
    if (Config::ShowLights())
    {
        const float indY = oy + 118.0f * S;
        const bool engOn = (pVeh->bEngineOn != 0);
        const bool litOn = (pVeh->bLightsOn != 0);
        DrawEngineIndicator(pDevice, ox + 332.0f * S, indY, 7.5f * S, engOn);
        DrawHeadlightIndicator(pDevice, ox + 358.0f * S, indY, 7.5f * S, litOn);
        DrawVectorLock(pDevice, ox + 383.0f * S, indY, 13.0f * S, isLocked,
                       isLocked ? D3DCOLOR_ARGB(255, 167, 139, 250) : D3DCOLOR_ARGB(80, 255, 255, 255),
                       D3DCOLOR_ARGB(160, 0, 0, 0));
    }
}

void Speedometer::RenderPlainCluster(IDirect3DDevice9* pDevice, CVehicle* pVeh, float scale, float screenW, float screenH,
                                     int intSpeed, const std::string& gearStr, int hpInt, float hpPct, int fuelInt, float fuelPct, bool isLocked, float odoDist)
{
    (void)pVeh;
    (void)gearStr;

    const float S = scale;
    const bool showFuel = ShouldShowFuel();
    const bool showHp   = Config::ShowHealth();

    const float clusterW = 196.0f * S;
    const float speedRowH = 52.0f * S;
    const float odoRowGap = 4.0f * S;
    const float odoRowH   = 18.0f * S;
    const float barsTopGap = 8.0f * S;
    const float barLabelH  = 13.0f * S;
    const float barGap     = 4.0f * S;
    const float barTrackH  = 5.0f * S;
    const float barBlockGap = 8.0f * S;

    float barsH = 0.0f;
    if (showFuel || showHp)
    {
        barsH += barsTopGap;
        if (showFuel) barsH += barLabelH + barGap + barTrackH;
        if (showFuel && showHp) barsH += barBlockGap;
        if (showHp)   barsH += barLabelH + barGap + barTrackH;
    }

    const float clusterH = speedRowH + odoRowGap + odoRowH + barsH;
    const float ox = screenW - (Config::GetOffsetX() * S) - clusterW;
    const float oy = screenH - (Config::GetOffsetY() * S) - clusterH;
    const float rightX = ox + clusterW;

    auto measText = [](ID3DXFont* f, const char* txt) -> float {
        if (!f || !txt || !txt[0]) return 0.0f;
        RECT rc = { 0, 0, 0, 0 };
        f->DrawTextA(nullptr, txt, -1, &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOCLIP, 0);
        return static_cast<float>(rc.right - rc.left);
    };

    auto drawShadowedText = [](ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD col, DWORD fmt) {
        if (!f || !txt || !txt[0]) return;
        const DWORD alpha = (col >> 24) & 0xFF;
        const DWORD shAlpha = (alpha * 220u) / 255u;
        const DWORD shCol = (shAlpha << 24);
        const float off = 1.2f;
        RECT rSh = { static_cast<LONG>(floorf(x)), static_cast<LONG>(floorf(y + off)),
                     static_cast<LONG>(ceilf(x + w)), static_cast<LONG>(ceilf(y + h + off)) };
        f->DrawTextA(nullptr, txt, -1, &rSh, fmt | DT_NOCLIP, shCol);
        RECT r = { static_cast<LONG>(floorf(x)), static_cast<LONG>(floorf(y)),
                   static_cast<LONG>(ceilf(x + w)), static_cast<LONG>(ceilf(y + h)) };
        f->DrawTextA(nullptr, txt, -1, &r, fmt | DT_NOCLIP, col);
    };

    // 1. Speed number + lowercase unit baseline-aligned on the right
    ID3DXFont* pNumFont  = s_pFontPlainNum   ? s_pFontPlainNum   : s_pFontSpeed;
    ID3DXFont* pUnitFont = s_pFontPlainUnit  ? s_pFontPlainUnit  : s_pFontUnit;
    ID3DXFont* pOdoFont  = s_pFontPlainOdo   ? s_pFontPlainOdo   : s_pFontOdo;
    ID3DXFont* pLblFont  = s_pFontPlainLabel ? s_pFontPlainLabel : s_pFontSmall;

    const bool isMph = (Config::GetUnit() != 0);
    const char* unitStr = isMph ? "mph" : "km/h";
    char spdBuf[16];
    sprintf_s(spdBuf, "%d", (std::max)(0, intSpeed));

    const float wUnit = measText(pUnitFont, unitStr);
    const float wNum  = measText(pNumFont, spdBuf);
    const float unitGap = 6.0f * S;
    const float unitX = rightX - wUnit;
    const float numX  = unitX - unitGap - wNum;

    drawShadowedText(pNumFont, spdBuf, numX, oy - 4.0f * S, wNum + 8.0f * S, speedRowH,
                     D3DCOLOR_ARGB(255, 255, 255, 255), DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
    drawShadowedText(pUnitFont, unitStr, unitX, oy + speedRowH - 19.0f * S, wUnit + 4.0f * S, 16.0f * S,
                     D3DCOLOR_ARGB(153, 255, 255, 255), DT_LEFT | DT_BOTTOM | DT_SINGLELINE);

    // 2. Lock icon + 6-digit odometer (right-aligned)
    const float odoY = oy + speedRowH + odoRowGap;
    float lockRightX = rightX;

    if (ShouldShowOdometer(odoDist) && pOdoFont)
    {
        const float dist = isMph ? (odoDist * 0.621371f) : odoDist;
        const int km = (std::max)(0, static_cast<int>(floorf(dist)));
        char fullBuf[24];
        sprintf_s(fullBuf, "%06d", km % 1000000);
        int firstNonZero = 5;
        for (int i = 0; i < 6; ++i)
        {
            if (fullBuf[i] != '0') { firstNonZero = i; break; }
        }
        std::string leadZeros(fullBuf, fullBuf + firstNonZero);
        std::string activeDigits(fullBuf + firstNonZero);
        const char* odoUnit = isMph ? "mi" : "km";

        const float wLead = measText(pOdoFont, leadZeros.c_str());
        const float wAct  = measText(pOdoFont, activeDigits.c_str());
        const float wKm   = measText(pOdoFont, odoUnit);
        const float kmGap = 3.0f * S;
        const float odoStartX = rightX - (wLead + wAct + kmGap + wKm);

        float curX = odoStartX;
        if (!leadZeros.empty())
        {
            drawShadowedText(pOdoFont, leadZeros.c_str(), curX, odoY, wLead + 4.0f * S, odoRowH,
                             D3DCOLOR_ARGB(90, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            curX += wLead;
        }
        drawShadowedText(pOdoFont, activeDigits.c_str(), curX, odoY, wAct + 4.0f * S, odoRowH,
                         D3DCOLOR_ARGB(255, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        curX += wAct + kmGap;
        drawShadowedText(pOdoFont, odoUnit, curX, odoY, wKm + 4.0f * S, odoRowH,
                         D3DCOLOR_ARGB(140, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        lockRightX = odoStartX - 8.0f * S;
    }

    // Crisp vector padlock matching the SVG prototype
    {
        const float lockSz = 13.0f * S;
        const float lockCx = lockRightX - lockSz * 0.5f;
        const float lockCy = odoY + odoRowH * 0.5f;
        const DWORD lockCol = isLocked ? D3DCOLOR_ARGB(255, 255, 255, 255) : D3DCOLOR_ARGB(140, 255, 255, 255);
        const DWORD shCol   = D3DCOLOR_ARGB(isLocked ? 210 : 120, 0, 0, 0);

        const float bodyW = lockSz * 0.80f;
        const float bodyH = lockSz * 0.56f;
        const float bodyX = lockCx - bodyW * 0.5f;
        const float bodyY = lockCy + lockSz * 0.5f - bodyH;
        const float shackleR = bodyW * 0.30f;
        const float shackleCy = bodyY - bodyH * 0.24f;
        const float stroke = (std::max)(1.2f, 1.4f * S);
        const float kPi = 3.14159265f;

        if (isLocked)
        {
            DrawRoundedRect(pDevice, bodyX, bodyY + 1.0f * S, bodyW, bodyH, 1.5f * S, shCol);
            DrawArc(pDevice, lockCx, shackleCy + 1.0f * S, shackleR, stroke, kPi, 2.0f * kPi, shCol, 14);
            DrawRoundedRect(pDevice, bodyX, bodyY, bodyW, bodyH, 1.5f * S, lockCol);
            DrawFilledRect(pDevice, lockCx - shackleR - stroke * 0.5f, shackleCy, stroke, bodyY - shackleCy + 0.5f * S, lockCol);
            DrawFilledRect(pDevice, lockCx + shackleR - stroke * 0.5f, shackleCy, stroke, bodyY - shackleCy + 0.5f * S, lockCol);
            DrawArc(pDevice, lockCx, shackleCy, shackleR, stroke, kPi, 2.0f * kPi, lockCol, 14);
        }
        else
        {
            DrawBorderRect(pDevice, bodyX, bodyY + 1.0f * S, bodyW, bodyH, stroke, shCol);
            DrawArc(pDevice, lockCx, shackleCy + 1.0f * S, shackleR, stroke, kPi, kPi * 1.72f, shCol, 12);
            DrawBorderRect(pDevice, bodyX, bodyY, bodyW, bodyH, stroke, lockCol);
            DrawFilledRect(pDevice, lockCx - shackleR - stroke * 0.5f, shackleCy, stroke, bodyY - shackleCy + 0.5f * S, lockCol);
            DrawArc(pDevice, lockCx, shackleCy, shackleR, stroke, kPi, kPi * 1.72f, lockCol, 12);
        }
    }

    // 3. FUEL & CAR Telemetry Bars
    auto drawPlainBar = [&](float y, const char* label, int pctInt, float pctRatio, DWORD fillCol) {
        const DWORD labelCol = D3DCOLOR_ARGB(153, 255, 255, 255);
        char pctBuf[16];
        sprintf_s(pctBuf, "%d%%", std::clamp(pctInt, 0, 100));
        const float wLbl = measText(pLblFont, label);
        const float wPct = measText(pLblFont, pctBuf);
        drawShadowedText(pLblFont, label, ox, y, wLbl + 4.0f * S, barLabelH, labelCol, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        drawShadowedText(pLblFont, pctBuf, rightX - wPct, y, wPct + 4.0f * S, barLabelH, labelCol, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        const float by = y + barLabelH + barGap;
        DrawFilledRect(pDevice, ox, by, clusterW, barTrackH, D3DCOLOR_ARGB(140, 0, 0, 0));
        DrawBorderRect(pDevice, ox, by, clusterW, barTrackH, 1.0f, D3DCOLOR_ARGB(178, 0, 0, 0));
        const float clamped = std::clamp(pctRatio, 0.0f, 1.0f);
        if (clamped > 0.005f)
            DrawFilledRect(pDevice, ox + 1.0f, by + 1.0f, (std::max)(1.0f, (clusterW - 2.0f) * clamped), (std::max)(1.0f, barTrackH - 2.0f), fillCol);
    };

    float curY = odoY + odoRowH + barsTopGap;
    if (showFuel)
    {
        const DWORD fuelCol = (fuelInt < 20) ? D3DCOLOR_ARGB(255, 245, 165, 36) : D3DCOLOR_ARGB(255, 255, 255, 255);
        drawPlainBar(curY, "F U E L", fuelInt, fuelPct, fuelCol);
        curY += barLabelH + barGap + barTrackH + barBlockGap;
    }
    if (showHp)
    {
        const DWORD hpCol = (hpInt < 30) ? D3DCOLOR_ARGB(255, 229, 57, 47) : D3DCOLOR_ARGB(255, 255, 255, 255);
        drawPlainBar(curY, "C A R", hpInt, hpPct, hpCol);
    }
}

// Shared by the HUD and the telemetry preview. All dimensions are in unscaled pixels.
void Speedometer::DrawPulse(IDirect3DDevice9* dev, float x, float y, float s, int speed,
                            int hp, int fuel, bool locked, bool lights, bool engine, float distance,
                            ID3DXFont* number, ID3DXFont* smallFont)
{
    constexpr DWORD white = 0xfff6f6fa, muted = 0xffc1c2cf, coral = 0xffff586b;
    const bool mph = Config::GetUnit() != 0;
    const bool showHp = Config::ShowHealth(), showFuel = ShouldShowFuel();
    const float width = 260*s;
    const DWORD bgAlpha = static_cast<DWORD>(std::clamp(Config::GetPulseBgOpacity(), 0, 100) * 255 / 100);

    // Pass 1: Draw all vector geometry (background, bars, speed strip, icons)
    if (bgAlpha > 0) DrawRoundedRect(dev,x,y,width,108*s,12*s,D3DCOLOR_ARGB(bgAlpha, 0x0b, 0x0b, 0x12));

    auto gaugeBar = [&](int amount, float top, bool bar) {
        if (!bar) return;
        const int pct = std::clamp(amount, 0, 100);
        const DWORD ink = pct <= 20 ? coral : white;
        DrawFilledRect(dev, x + 144 * s, y + (top + 21) * s, 99 * s, 3 * s, 0xff3d3d4a);
        if (pct) DrawFilledRect(dev, x + 144 * s, y + (top + 21) * s, .99f * pct * s, 3 * s, ink);
    };
    if (showHp)   gaugeBar(hp,   showFuel ? 9.f : 24.f, true);
    if (showFuel) gaugeBar(fuel, showHp ? 40.f : 24.f, Config::ShowFuelBar());

    // A continuous speed strip keeps its physical range when switching units.
    const float fill = std::clamp(speed / (mph ? 155.343f : 250.f),0.f,1.f);
    DrawFilledRect(dev,x+16*s,y+74*s,228*s,3*s,0xff393943);
    if(fill>0) DrawFilledRect(dev,x+16*s,y+74*s,228*s*fill,3*s,coral);

    const float row = y + 92.f * s;
    const DWORD offInk = 0xff707284;
    const DWORD lightCol = lights ? 0xff22c55e : offInk;
    const DWORD engineCol = engine ? 0xfff59e0b : offInk;

    // Clean bare headlight icon (D-dome + 3 rays) matching the lock icon style
    if (Config::ShowLights())
    {
        const float lx = x + 190.f * s;
        const float beamW = 4.2f * s;
        const float beamH = (std::max)(1.0f, 1.25f * s);
        for (int r = -1; r <= 1; ++r)
        {
            const float ry = row + r * 3.1f * s - beamH * 0.5f;
            DrawFilledRect(dev, lx - 6.8f * s, ry, beamW, beamH, lightCol);
        }
        // Right D-shaped headlamp dome drawn as a crisp half-ring (works cleanly at any BG opacity)
        constexpr float kPi = 3.14159265f;
        const float domeThick = (std::max)(1.2f, 1.35f * s);
        DrawArc(dev, lx + 0.6f * s, row, 3.8f * s, domeThick, -0.5f * kPi, 0.5f * kPi, lightCol, 14);
        DrawFilledRect(dev, lx + 0.1f * s, row - 4.35f * s, domeThick, 8.7f * s, lightCol);
    }

    // Clean bare engine block silhouette (matches check-engine dashboard icon)
    {
        const float ex = x + 214.f * s;
        const float t = (std::max)(1.0f, 1.2f * s);
        // Main body block (solid when on, crisp outline when off so it stays transparent over any background)
        if (engine)
            DrawRoundedRect(dev, ex - 5.6f * s, row - 3.2f * s, 11.2f * s, 7.2f * s, 1.4f * s, engineCol);
        else
            DrawBorderRect(dev, ex - 5.6f * s, row - 3.2f * s, 11.2f * s, 7.2f * s, t, engineCol);
        // Top cap & neck
        DrawFilledRect(dev, ex - 1.0f * s, row - 5.0f * s, 2.0f * s, 2.0f * s, engineCol);
        DrawFilledRect(dev, ex - 2.8f * s, row - 5.6f * s, 5.6f * s, t, engineCol);
        // Left intake stub
        DrawFilledRect(dev, ex - 7.3f * s, row - 0.8f * s, 1.9f * s, 2.4f * s, engineCol);
        DrawFilledRect(dev, ex - 7.8f * s, row - 2.4f * s, t, 5.4f * s, engineCol);
        // Right pulley/exhaust stub
        DrawFilledRect(dev, ex + 5.4f * s, row - 0.8f * s, 1.9f * s, 2.4f * s, engineCol);
        // Lower oil sump lip
        DrawFilledRect(dev, ex - 3.6f * s, row + 3.8f * s, 7.2f * s, 1.5f * s, engineCol);
    }

    DrawVectorLock(dev, x + 237.f * s, row, 12.f * s, locked, locked ? white : 0x38ffffff, locked ? white : muted);

    // Pass 2: Batch all text through one cached ID3DXSprite (eliminates 7 internal D3DX9 StateBlocks/frame)
    EnsureTextSprite(dev);
    const bool useSprite = (s_pTextSprite != nullptr) &&
        SUCCEEDED(s_pTextSprite->Begin(D3DXSPRITE_ALPHABLEND | D3DXSPRITE_DONOTSAVESTATE));
    ID3DXSprite* spr = useSprite ? s_pTextSprite : nullptr;

    auto text = [&](ID3DXFont* font,const char* str,float left,float top,float w,float h,DWORD color,DWORD align){
        if(!font) return;
        RECT rc{LONG(x+left*s),LONG(y+top*s),LONG(x+(left+w)*s),LONG(y+(top+h)*s)};
        font->DrawTextA(spr,str,-1,&rc,align|DT_VCENTER|DT_SINGLELINE|DT_NOCLIP,color);
    };

    char digits[16];
    sprintf_s(digits,"%d",speed);
    text(number,digits,10,0,showHp||showFuel ? 119.f : 240.f,74,white,DT_CENTER);

    auto gaugeText = [&](const char* name,int amount,float top){
        int pct = std::clamp(amount,0,100);
        char value[12];
        sprintf_s(value,"%d%%",pct);
        const DWORD ink = pct<=20 ? coral : white;
        text(smallFont,name,144,top,48,18,muted,DT_LEFT);
        text(smallFont,value,191,top,52,18,ink,DT_RIGHT);
    };
    if(showHp) gaugeText("HP",hp,showFuel ? 9.f : 24.f);
    if(showFuel) gaugeText("FUEL",fuel,showHp ? 40.f : 24.f);

    text(smallFont,mph?"MPH":"KM/H",16,80,54,24,white,DT_LEFT);
    if (ShouldShowOdometer(distance)) {
        char odo[32];
        sprintf_s(odo,"%06d %s",(std::max)(0,int(distance*(mph?.621371f:1.f))),mph?"mi":"km");
        text(smallFont,odo,67,80,105,24,muted,DT_CENTER);
    }

    if (useSprite)
    {
        s_pTextSprite->End();
        Restore2DStatesAfterSprite(dev);
    }
}

// Style 9: Digital Bold (1:1 SVG viewBox="0 0 280 210", cropped to content origin x=38..256, y=36..196)
void Speedometer::DrawDigitalBold(IDirect3DDevice9* dev, float x, float y, float s, int speed,
                                  int hp, int fuel, bool locked, bool lights, bool engine, float distance,
                                  ID3DXFont* spdFont, ID3DXFont* unitFont, ID3DXFont* hpFont, ID3DXFont* odoFont, ID3DXFont* kmFont)
{
    if (!dev) return;

    constexpr float kPi = 3.14159265f;
    constexpr DWORD COL_G        = D3DCOLOR_ARGB(255, 47, 211, 106);   // #2fd36a
    constexpr DWORD COL_DIM      = D3DCOLOR_ARGB(72, 255, 255, 255);   // rgba(255,255,255,.28)
    constexpr DWORD COL_ZERO     = D3DCOLOR_ARGB(77, 255, 255, 255);   // rgba(255,255,255,.30)
    constexpr DWORD COL_WHITE    = D3DCOLOR_ARGB(255, 255, 255, 255);
    constexpr DWORD COL_HP_LOW   = D3DCOLOR_ARGB(255, 255, 90, 77);    // #ff5a4d
    constexpr DWORD COL_FUEL_ON  = D3DCOLOR_ARGB(255, 232, 237, 245);  // #e8edf5
    constexpr DWORD COL_FUEL_LOW = D3DCOLOR_ARGB(255, 255, 176, 32);   // #ffb020
    constexpr DWORD COL_FUEL_OFF = D3DCOLOR_ARGB(51, 255, 255, 255);   // rgba(255,255,255,.20)
    constexpr DWORD COL_SH_BAR   = D3DCOLOR_ARGB(85, 0, 0, 0);

    const bool showHp   = Config::ShowHealth();
    const bool showFuel = ShouldShowFuel();
    const bool showOdo  = ShouldShowOdometer(distance);
    const int hpClamped   = std::clamp(hp, 0, 100);
    const int fuelClamped = std::clamp(fuel, 0, 100);
    const bool lowFuel    = (fuelClamped < 20);
    const bool lowHp      = (hpClamped < 30);

    // Map SVG coordinates (origin at 38, 36) to screen pixels
    auto px = [&](float ux) -> float { return x + (ux - 38.0f) * s; };
    auto py = [&](float uy) -> float { return y + (uy - 36.0f) * s; };

    // Batched geometry buffers: untextured bars/divider + supersampled SDF icon quads
    static std::vector<SpeedoVertex2D> s_verts;
    static std::vector<SpeedoTexVertex2D> s_iconVerts;
    s_verts.clear();
    s_iconVerts.clear();
    s_verts.reserve(320);
    s_iconVerts.reserve(96);

    auto pushTri = [&](float x0, float y0, float x1, float y1, float x2, float y2, DWORD col) {
        s_verts.push_back({ x0, y0, 0.0f, 1.0f, col });
        s_verts.push_back({ x1, y1, 0.0f, 1.0f, col });
        s_verts.push_back({ x2, y2, 0.0f, 1.0f, col });
    };

    auto pushQuad = [&](float qx, float qy, float qw, float qh, DWORD col) {
        pushTri(qx, qy, qx + qw, qy, qx, qy + qh, col);
        pushTri(qx + qw, qy, qx + qw, qy + qh, qx, qy + qh, col);
    };

    auto shadowFor = [](DWORD col) -> DWORD {
        const DWORD a = (col >> 24) & 0xFFu;
        const DWORD shA = (a * 125u) / 255u;
        return (shA << 24);
    };

    const float shY = 1.4f * s;

    // Queue a supersampled SDF icon quad (slot 0..5) with clean unified drop shadow
    auto pushIconQuad = [&](int slot, float svgCx, float svgCy, float iconScale, DWORD col) {
        // Atlas tile covers SVG [-2..26] (28 units, centered on 12,12 -> half span = 14 units)
        const float halfPx = 14.0f * iconScale * s;
        const float cx = px(svgCx);
        const float cy = py(svgCy);
        const float u0 = (static_cast<float>(slot) + 0.004f) / 6.0f;
        const float u1 = (static_cast<float>(slot + 1) - 0.004f) / 6.0f;
        const float v0 = 0.004f;
        const float v1 = 0.996f;

        auto emit = [&](float dy, DWORD c) {
            if (((c >> 24) & 0xFFu) == 0) return;
            const float x0 = cx - halfPx - 0.5f;
            const float y0 = cy - halfPx + dy - 0.5f;
            const float x1 = cx + halfPx - 0.5f;
            const float y1 = cy + halfPx + dy - 0.5f;
            s_iconVerts.push_back({ x0, y0, 0.0f, 1.0f, c, u0, v0 });
            s_iconVerts.push_back({ x1, y0, 0.0f, 1.0f, c, u1, v0 });
            s_iconVerts.push_back({ x0, y1, 0.0f, 1.0f, c, u0, v1 });
            s_iconVerts.push_back({ x1, y0, 0.0f, 1.0f, c, u1, v0 });
            s_iconVerts.push_back({ x1, y1, 0.0f, 1.0f, c, u1, v1 });
            s_iconVerts.push_back({ x0, y1, 0.0f, 1.0f, c, u0, v1 });
        };

        emit(shY, shadowFor(col));
        emit(0.0f, col);
    };

    // -------------------------------------------------------------------------
    // 1. Top-Right Car HP Wrench Icon (bigger 0.80 wrench + 16.5px HP%, flush right at 230.0)
    // -------------------------------------------------------------------------
    const DWORD hpCol = lowHp ? COL_HP_LOW : COL_G;
    char hpBuf[12];
    sprintf_s(hpBuf, "%d%%", hpClamped);
    const float rightEdgeSvg = 230.0f;
    if (showHp)
    {
        float hpTextW = 42.0f * s;
        if (hpFont)
        {
            RECT rcHpM = { 0, 0, 0, 0 };
            hpFont->DrawTextA(nullptr, hpBuf, -1, &rcHpM, DT_CALCRECT | DT_SINGLELINE | DT_NOCLIP, 0);
            hpTextW = static_cast<float>(rcHpM.right - rcHpM.left);
        }
        const float wrenchCxSvg = rightEdgeSvg - (hpTextW / s) - 11.5f;
        pushIconQuad(0, wrenchCxSvg, 53.5f, 0.80f, hpCol);
    }

    // Row Y shifts when optional sections are disabled so there are no empty gaps
    const float odoTopSvg  = showFuel ? 131.0f : 106.0f;
    const float divLineSvg = (showFuel ? 0.0f : -25.0f) + (showOdo ? 165.5f : 132.5f);
    const float iconRowSvg = (showFuel ? 0.0f : -25.0f) + (showOdo ? 183.0f : 150.0f);

    // -------------------------------------------------------------------------
    // 2. Fuel Row: Pump Icon (49, 112.5, scale 0.78) + 24 Clean Segmented Bars (62..230)
    // -------------------------------------------------------------------------
    if (showFuel)
    {
        const DWORD fuelIconCol = lowFuel ? COL_FUEL_LOW : COL_WHITE;
        const DWORD fuelBarCol  = lowFuel ? COL_FUEL_LOW : COL_FUEL_ON;
        pushIconQuad(1, 49.0f, 112.5f, 0.78f, fuelIconCol);

        // 24 clean segmented fuel bars spanning x=62..230 (flush with rightEdgeSvg)
        constexpr int kFuelSegs = 24;
        const int litSegs = static_cast<int>(roundf((static_cast<float>(fuelClamped) / 100.0f) * static_cast<float>(kFuelSegs)));
        const float bw = 4.6f * s;
        const float bh = 11.0f * s;
        const float by = py(107.0f);
        for (int i = 0; i < kFuelSegs; ++i)
        {
            const float bx = px(62.0f + static_cast<float>(i) * 7.104f);
            pushQuad(bx, by + 1.2f * s, bw, bh, COL_SH_BAR);
            pushQuad(bx, by, bw, bh, (i < litSegs) ? fuelBarCol : COL_FUEL_OFF);
        }
    }

    // -------------------------------------------------------------------------
    // 3. Odometer: Variant 4 ("Glass boxes") — 6 dark glass tiles with 1px subtle border + clean boxless KM
    // -------------------------------------------------------------------------
    static const float kOdoBoxX[6] = { 44.0f, 69.0f, 94.0f, 123.5f, 148.5f, 173.5f };
    constexpr float kOdoBoxW = 21.5f;
    constexpr float kOdoBoxH = 26.0f;
    constexpr float kKmBoxX  = 200.0f;
    constexpr float kKmBoxW  = 30.0f;

    auto drawRoundedGlassBorder = [&](float rx0, float ry0, float rw, float rh, float rad, float thick, DWORD col) {
        const float r = (std::min)(rad, (std::min)(rw * 0.5f, rh * 0.5f));
        const float rIn = (std::max)(0.0f, r - thick);
        constexpr int segs = 5;
        constexpr float kPiL = 3.14159265f;
        constexpr float kHalfPi = kPiL * 0.5f;
        const int totalPts = (segs + 1) * 4;
        SpeedoVertex2D ring[(segs + 1) * 4 * 2 + 2];
        struct Corner { float ox, oy, ix, iy, a0; };
        const Corner c[4] = {
            { rx0 + rw - r, ry0 + r,      rx0 + rw - thick - rIn, ry0 + thick + rIn,      -kHalfPi },
            { rx0 + rw - r, ry0 + rh - r, rx0 + rw - thick - rIn, ry0 + rh - thick - rIn, 0.0f },
            { rx0 + r,      ry0 + rh - r, rx0 + thick + rIn,      ry0 + rh - thick - rIn, kHalfPi },
            { rx0 + r,      ry0 + r,      rx0 + thick + rIn,      ry0 + thick + rIn,      kPiL }
        };
        int idx = 0;
        for (int ci = 0; ci < 4; ++ci)
        {
            for (int si = 0; si <= segs; ++si)
            {
                const float a = c[ci].a0 + (static_cast<float>(si) / static_cast<float>(segs)) * kHalfPi;
                const float ca = cosf(a), sa = sinf(a);
                ring[idx * 2 + 0] = { c[ci].ox + ca * r,   c[ci].oy + sa * r,   0.0f, 1.0f, col };
                ring[idx * 2 + 1] = { c[ci].ix + ca * rIn, c[ci].iy + sa * rIn, 0.0f, 1.0f, col };
                ++idx;
            }
        }
        ring[idx * 2 + 0] = ring[0];
        ring[idx * 2 + 1] = ring[1];
        dev->SetTexture(0, nullptr);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        dev->SetFVF(FVF_SPEEDO2D);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(totalPts * 2), ring, sizeof(SpeedoVertex2D));
    };

    if (showOdo)
    {
        const float boxRad = 5.0f * s;
        const float borderT = (std::max)(1.0f, 1.0f * s);
        for (int i = 0; i < 6; ++i)
        {
            const float bx = px(kOdoBoxX[i]);
            const float by = py(odoTopSvg);
            DrawRoundedRect(dev, bx, by, kOdoBoxW * s, kOdoBoxH * s, boxRad, D3DCOLOR_ARGB(56, 0, 0, 0));
            drawRoundedGlassBorder(bx, by, kOdoBoxW * s, kOdoBoxH * s, boxRad, borderT, D3DCOLOR_ARGB(30, 255, 255, 255));
        }
    }

    // Subtle horizontal fading hairline divider above the 4 bottom icons (like FPlayT)
    {
        const float ly = py(divLineSvg);
        const float lh = (std::max)(1.0f, 1.0f * s);
        const float lx0 = px(44.0f);
        const float lx1 = px(82.0f);
        const float lx2 = px(192.0f);
        const float lx3 = px(230.0f);
        const DWORD c0 = D3DCOLOR_ARGB(0, 255, 255, 255);
        const DWORD c1 = D3DCOLOR_ARGB(44, 255, 255, 255);
        auto pushLineGrad = [&](float a, float b, DWORD ca, DWORD cb) {
            s_verts.push_back({ a, ly,      0.0f, 1.0f, ca });
            s_verts.push_back({ b, ly,      0.0f, 1.0f, cb });
            s_verts.push_back({ a, ly + lh, 0.0f, 1.0f, ca });
            s_verts.push_back({ b, ly,      0.0f, 1.0f, cb });
            s_verts.push_back({ b, ly + lh, 0.0f, 1.0f, cb });
            s_verts.push_back({ a, ly + lh, 0.0f, 1.0f, ca });
        };
        pushLineGrad(lx0, lx1, c0, c1);
        pushLineGrad(lx1, lx2, c1, c1);
        pushLineGrad(lx2, lx3, c1, c0);
    }

    // -------------------------------------------------------------------------
    // 4. Bottom 4 Status Icons (evenly centered across 44..230: 68, 114, 160, 206)
    // -------------------------------------------------------------------------
    if (Config::ShowLights())
        pushIconQuad(2, 68.0f, iconRowSvg, 0.95f, lights ? COL_G : COL_DIM);

    pushIconQuad(3, 114.0f, iconRowSvg, 0.95f, locked ? COL_G : COL_DIM);
    pushIconQuad(4, 160.0f, iconRowSvg, 0.95f, engine ? COL_G : COL_DIM);

    {
        const bool warn = (showFuel && lowFuel) || (showHp && lowHp);
        DWORD col = COL_DIM;
        if (warn)
        {
            const bool blinkHi = ((GetTickCount() % 1000u) < 600u);
            col = D3DCOLOR_ARGB(blinkHi ? 255 : 64, 255, 75, 75); // #ff4b4b
        }
        pushIconQuad(5, 206.0f, iconRowSvg, 0.95f, col);
    }

    // Flush untextured geometry (fuel bars + hairline divider) in 1 draw call
    if (!s_verts.empty())
    {
        dev->SetTexture(0, nullptr);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        dev->SetFVF(FVF_SPEEDO2D);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(s_verts.size() / 3), s_verts.data(), sizeof(SpeedoVertex2D));
    }

    // Flush all 6 supersampled SDF icons in 1 textured draw call (zero overlap / corner artifacts)
    if (!s_iconVerts.empty())
    {
        if (IDirect3DTexture9* pAtlas = EnsureBoldIconAtlas(dev))
        {
            dev->SetTexture(0, pAtlas);
            dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            dev->SetFVF(FVF_SPEEDO2D_TEX);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(s_iconVerts.size() / 3), s_iconVerts.data(), sizeof(SpeedoTexVertex2D));
            dev->SetTexture(0, nullptr);
        }
    }

    // -------------------------------------------------------------------------
    // 5. Batched Text Pass (single ID3DXSprite Begin/End)
    // -------------------------------------------------------------------------
    EnsureTextSprite(dev);
    const bool useSprite = (s_pTextSprite != nullptr) &&
        SUCCEEDED(s_pTextSprite->Begin(D3DXSPRITE_ALPHABLEND | D3DXSPRITE_DONOTSAVESTATE));
    ID3DXSprite* spr = useSprite ? s_pTextSprite : nullptr;

    auto drawTextSh = [&](ID3DXFont* f, const char* txt, float left, float top, float right, float bottom, DWORD col, DWORD align) {
        if (!f || !txt || !txt[0]) return;
        const DWORD alpha = (col >> 24) & 0xFFu;
        const DWORD shCol = ((alpha * 165u) / 255u) << 24;
        RECT rSh = {
            static_cast<LONG>(floorf(left)),
            static_cast<LONG>(floorf(top + shY)),
            static_cast<LONG>(ceilf(right)),
            static_cast<LONG>(ceilf(bottom + shY))
        };
        f->DrawTextA(spr, txt, -1, &rSh, align | DT_SINGLELINE | DT_NOCLIP, shCol);
        RECT rc = {
            static_cast<LONG>(floorf(left)),
            static_cast<LONG>(floorf(top)),
            static_cast<LONG>(ceilf(right)),
            static_cast<LONG>(ceilf(bottom))
        };
        f->DrawTextA(spr, txt, -1, &rc, align | DT_SINGLELINE | DT_NOCLIP, col);
    };

    // 5a. Speed 3-digit zero-padded ("050" -> dim "0" + white "50") at x=44, baseline y=88
    if (spdFont)
    {
        char spdStr[16];
        sprintf_s(spdStr, "%03d", (std::max)(0, speed));
        const int len = static_cast<int>(strlen(spdStr));
        int k = len - 1;
        for (int i = 0; i < len; ++i)
        {
            if (spdStr[i] != '0') { k = i; break; }
        }
        std::string lead(spdStr, spdStr + k);
        std::string act(spdStr + k);

        const float spdTop = py(28.0f);
        const float spdBot = py(88.0f + 13.5f); // align baseline cleanly to SVG y=88
        float curX = px(44.0f);
        if (!lead.empty())
        {
            RECT rcM = { 0, 0, 0, 0 };
            spdFont->DrawTextA(nullptr, lead.c_str(), -1, &rcM, DT_CALCRECT | DT_SINGLELINE | DT_NOCLIP, 0);
            const float wLead = static_cast<float>(rcM.right - rcM.left);
            drawTextSh(spdFont, lead.c_str(), curX, spdTop, curX + wLead + 4.0f, spdBot, COL_ZERO, DT_LEFT | DT_BOTTOM);
            curX += wLead;
        }
        drawTextSh(spdFont, act.c_str(), curX, spdTop, curX + 160.0f * s, spdBot, COL_WHITE, DT_LEFT | DT_BOTTOM);
    }

    // 5b. Unit "KM/H" right-aligned cleanly to right edge (230.0)
    if (unitFont)
    {
        const float uTop = py(68.0f);
        const float uBot = py(88.0f + 4.0f);
        drawTextSh(unitFont, "KM/H", px(160.0f), uTop, px(rightEdgeSvg), uBot, COL_WHITE, DT_RIGHT | DT_BOTTOM);
    }

    // 5c. Car HP text ("100%" / "78%") right-aligned cleanly to right edge (230.0)
    if (showHp && hpFont)
    {
        const float hTop = py(40.0f);
        const float hBot = py(60.0f + 3.6f);
        drawTextSh(hpFont, hpBuf, px(165.0f), hTop, px(rightEdgeSvg), hBot, hpCol, DT_RIGHT | DT_BOTTOM);
    }

    // 5d. Odometer 6 individual digit boxes + low baseline dot + separate [KM] badge
    if (showOdo)
    {
        const int kmVal = (std::max)(0, static_cast<int>(floorf(distance))) % 1000000;
        char od[16];
        sprintf_s(od, "%06d", kmVal);
        int ok = 5;
        for (int i = 0; i < 6; ++i)
        {
            if (od[i] != '0') { ok = i; break; }
        }
        const float pillTop = py(odoTopSvg);
        const float pillBot = py(odoTopSvg + kOdoBoxH);

        if (odoFont)
        {
            char ch[2] = { 0, 0 };
            for (int i = 0; i < 6; ++i)
            {
                ch[0] = od[i];
                const float bx0 = px(kOdoBoxX[i]);
                const float bx1 = px(kOdoBoxX[i] + kOdoBoxW);
                drawTextSh(odoFont, ch, bx0, pillTop, bx1, pillBot,
                           (i < ok) ? COL_ZERO : COL_WHITE, DT_CENTER | DT_VCENTER);
            }
            // Low dot between digit 2 (ends 115.5) and digit 3 (starts 123.5) -> center 119.5
            const float dotCx = px(119.5f);
            const DWORD dotCol = (ok > 2) ? COL_ZERO : D3DCOLOR_ARGB(200, 255, 255, 255);
            drawTextSh(odoFont, ".", dotCx - 6.0f * s, pillTop + 4.0f * s, dotCx + 6.0f * s, pillBot + 2.0f * s, dotCol, DT_CENTER | DT_VCENTER);
        }

        if (kmFont)
        {
            drawTextSh(kmFont, "KM", px(kKmBoxX), pillTop, px(kKmBoxX + kKmBoxW), pillBot,
                       D3DCOLOR_ARGB(184, 255, 255, 255), DT_CENTER | DT_VCENTER);
        }
    }

    if (useSprite)
    {
        s_pTextSprite->End();
        Restore2DStatesAfterSprite(dev);
    }
}
