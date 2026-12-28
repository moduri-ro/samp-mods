#include "CardHud.h"
#include "Config.h"
#include "SettingsMenu.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "EmbeddedFpsFont.h"
#include "WinterFistArt.h"
#include "ModuriWelcome.h"
#include "ModuriNav.h"
#include "../../../shared/ChatSurface.h"
#include "Logger.h"
#include "PerfLog.h"
#include "plugin.h"
#include "CPlayerPed.h"
#include "CPlayerInfo.h"
#include "CWanted.h"
#include "CWorld.h"
#include "CTimer.h"
#include "CMenuManager.h"
#include "CTheZones.h"
#include "CText.h"
#include "CStats.h"
#include "CHud.h"
#include "CWeather.h"
#include "CWeapon.h"
#include "CWeaponInfo.h"
#include "CModelInfo.h"
#include "CTxdStore.h"
#include "CPedIntelligence.h"
#include "CTaskSimpleSwim.h"
#include "RenderWare.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>
#include <deque>
namespace
{
    struct HudVertex2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_HUD2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    // Modern GTA San Andreas Design Tokens (matching FiveM / RakSAMP #sa-hud)
    constexpr DWORD COL_HEALTH_FILL = D3DCOLOR_ARGB(255, 239, 68, 68);   // Vibrant Red (#ef4444)
    constexpr DWORD COL_HEALTH_BG   = D3DCOLOR_ARGB(220, 35, 12, 12);    // Dark Red Track
    constexpr DWORD COL_ARMOUR_FILL = D3DCOLOR_ARGB(255, 203, 213, 225); // Balanced Steel Silver (#cbd5e1) - prevents bottom irradiation bloom
    constexpr DWORD COL_ARMOUR_BG   = D3DCOLOR_ARGB(220, 25, 28, 36);    // Dark Slate Track
    constexpr DWORD COL_MONEY_GREEN = D3DCOLOR_ARGB(255, 74, 222, 128);  // Vibrant Green (#4ade80)
    constexpr DWORD COL_TEXT_WHITE  = D3DCOLOR_ARGB(255, 255, 255, 255);
    constexpr DWORD COL_TEXT2       = D3DCOLOR_ARGB(255, 197, 203, 218); // #C5CBDA Muted Silver Text
    constexpr DWORD COL_OUTLINE     = D3DCOLOR_ARGB(255, 0, 0, 0);       // Solid Black Outline
    constexpr DWORD COL_BOX_BG      = D3DCOLOR_ARGB(190, 12, 12, 16);    // Dark Semi-transparent Card
    constexpr DWORD COL_BOX_BOR     = D3DCOLOR_ARGB(100, 255, 255, 255);  // Subtle Glass Highlight Border
    std::string FormatMoneyCommas(int money)
    {
        return CardHud::FormatMoneyCommas(money);
    }
}
ID3DXFont* CardHud::s_pFontClock = nullptr;
ID3DXFont* CardHud::s_pFontDate = nullptr;
ID3DXFont* CardHud::s_pFontMoney = nullptr;
ID3DXFont* CardHud::s_pFontWeaponClip = nullptr;
ID3DXFont* CardHud::s_pFontLabel = nullptr;
ID3DXFont* CardHud::s_pFontMetaVal = nullptr;
ID3DXFont* CardHud::s_pFontSmall = nullptr;
ID3DXFont* CardHud::s_pFontFps[3] = { nullptr, nullptr, nullptr };
static ID3DXFont* essentialFonts[6]{};
static float essentialScale(float height)
{
    return std::clamp(height / 1600.f, .64f, 1.35f) * Config::GetScale();
}
static void releaseEssentialFonts()
{
    for (auto& f : essentialFonts) if (f) { f->Release(); f = nullptr; }
}
ID3DXFont* CardHud::s_pFontBoldTime = nullptr;
ID3DXFont* CardHud::s_pFontBoldCash = nullptr;
ID3DXFont* CardHud::s_pFontBoldHp = nullptr;
ID3DXFont* CardHud::s_pFontBoldInfo = nullptr;
ID3DXFont* CardHud::s_pFontBoldMicro = nullptr;
static IDirect3DTexture9* s_pCashDeltaTex = nullptr;
static std::string s_cashDeltaTexKey;
static int s_cashDeltaTexW = 0;
static int s_cashDeltaTexH = 0;
// Shared sprite fallback for rare uncached/aborted DrawTextA calls
static ID3DXSprite* s_pTextSprite = nullptr;
static bool s_textBatchActive = false;
static bool s_legacySpriteActive = false;
static IDirect3DDevice9* s_activeRenderDevice = nullptr;
// Cached state block — reused across frames instead of Create+Release per frame.
static IDirect3DStateBlock9* s_pCachedStateBlock = nullptr;
// Dirty flags for 2D primitive and textured-quad render states.
static bool s_primitiveStatesDirty = true;
static bool s_texRectStatesDirty = true;

struct HudTexVert
{
    float x, y, z, rhw;
    DWORD color;
    float u, v;
};

struct TextTexBucket
{
    IDirect3DTexture9* tex = nullptr;
    std::vector<HudTexVert> verts;
};
static constexpr int MAX_TEXT_TEX_BUCKETS = 12;
static TextTexBucket s_textTexBuckets[MAX_TEXT_TEX_BUCKETS];
static int s_textTexBucketCount = 0;

static void EnsureTexRectStates(IDirect3DDevice9* pDevice)
{
    if (!pDevice || !s_texRectStatesDirty)
        return;
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    pDevice->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
        D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);
    pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    s_texRectStatesDirty = false;
}

static void ClearPendingTextBuckets()
{
    for (int i = 0; i < s_textTexBucketCount; ++i)
    {
        s_textTexBuckets[i].verts.clear();
        s_textTexBuckets[i].tex = nullptr;
    }
    s_textTexBucketCount = 0;
}

static void FlushTextBatch()
{
    if (!s_textBatchActive)
        return;

    const LARGE_INTEGER t0 = PerfLog::Now();
    bool flushed = false;
    if (s_textTexBucketCount > 0 && s_activeRenderDevice)
    {
        EnsureTexRectStates(s_activeRenderDevice);
        for (int i = 0; i < s_textTexBucketCount; ++i)
        {
            TextTexBucket& b = s_textTexBuckets[i];
            if (b.tex && !b.verts.empty())
            {
                s_activeRenderDevice->SetTexture(0, b.tex);
                s_activeRenderDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(b.verts.size() / 3), b.verts.data(), sizeof(HudTexVert));
                if (PerfLog::s_enabled)
                    PerfLog::g_acc.texDIPs++;
                flushed = true;
            }
            b.verts.clear();
            b.tex = nullptr;
        }
        s_textTexBucketCount = 0;
        s_primitiveStatesDirty = true;
        s_texRectStatesDirty = true;
    }

    if (s_pTextSprite && s_legacySpriteActive)
    {
        s_pTextSprite->End();
        s_legacySpriteActive = false;
        s_primitiveStatesDirty = true;
        s_texRectStatesDirty = true;
        flushed = true;
    }

    s_textBatchActive = false;
    if (PerfLog::s_enabled && flushed)
    {
        PerfLog::g_acc.flushCount++;
        PerfLog::AddTicks(PerfLog::g_acc.textFlush, t0);
    }
}

static bool BeginLegacySpriteBatch()
{
    if (!s_pTextSprite)
        return false;
    if (!s_legacySpriteActive)
    {
        if (FAILED(s_pTextSprite->Begin(
                D3DXSPRITE_ALPHABLEND | D3DXSPRITE_SORT_TEXTURE |
                D3DXSPRITE_DONOTSAVESTATE | D3DXSPRITE_DO_NOT_ADDREF_TEXTURE)))
            return false;
        s_legacySpriteActive = true;
        s_textBatchActive = true;
        s_primitiveStatesDirty = true;
        s_texRectStatesDirty = true;
    }
    return true;
}

// Fast FNV-1a helper for fixed-size text measurement & glyph caches
static uint32_t HashTextKey(const char* s)
{
    uint32_t h = 2166136261u;
    if (!s) return h;
    while (*s)
    {
        h ^= static_cast<unsigned char>(*s++);
        h *= 16777619u;
    }
    return h;
}

struct MeasureCacheEntry
{
    ID3DXFont* font = nullptr;
    float w = 0.0f;
    float h = 0.0f;
    char text[64] = { 0 };
};
static constexpr int MEASURE_CACHE_SIZE = 128;
static MeasureCacheEntry s_measureCache[MEASURE_CACHE_SIZE];

static void MeasureTextSizeCached(ID3DXFont* pFont, const char* text, float& outW, float& outH)
{
    outW = 0.0f;
    outH = 0.0f;
    if (!pFont || !text || text[0] == '\0')
        return;

    const size_t len = strlen(text);
    if (len < sizeof(MeasureCacheEntry::text))
    {
        const uint32_t hash = HashTextKey(text) ^ (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pFont)) * 2654435761u);
        MeasureCacheEntry& slot = s_measureCache[hash & (MEASURE_CACHE_SIZE - 1)];
        if (slot.font == pFont && strcmp(slot.text, text) == 0)
        {
            outW = slot.w;
            outH = slot.h;
            return;
        }

        RECT rc = { 0, 0, 0, 0 };
        pFont->DrawTextA(nullptr, text, static_cast<INT>(len), &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        outW = static_cast<float>(rc.right - rc.left);
        outH = static_cast<float>(rc.bottom - rc.top);

        slot.font = pFont;
        slot.w = outW;
        slot.h = outH;
        memcpy(slot.text, text, len + 1);
        return;
    }

    RECT rc = { 0, 0, 0, 0 };
    pFont->DrawTextA(nullptr, text, -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
    outW = static_cast<float>(rc.right - rc.left);
    outH = static_cast<float>(rc.bottom - rc.top);
}

static float MeasureTextWidthCached(ID3DXFont* pFont, const char* text)
{
    float w = 0.0f, h = 0.0f;
    MeasureTextSizeCached(pFont, text, w, h);
    return w;
}

struct TexDimCacheEntry
{
    IDirect3DTexture9* tex = nullptr;
    UINT w = 0;
    UINT h = 0;
    D3DFORMAT fmt = D3DFMT_UNKNOWN;
};
static constexpr int TEX_DIM_CACHE_SIZE = 32;
static TexDimCacheEntry s_texDimCache[TEX_DIM_CACHE_SIZE];

static bool GetTextureInfoCached(IDirect3DTexture9* pTex, UINT& outW, UINT& outH, D3DFORMAT* outFmt = nullptr)
{
    if (!pTex)
        return false;
    const uint32_t idx = (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pTex)) >> 4) & (TEX_DIM_CACHE_SIZE - 1);
    TexDimCacheEntry& entry = s_texDimCache[idx];
    if (entry.tex == pTex)
    {
        outW = entry.w;
        outH = entry.h;
        if (outFmt) *outFmt = entry.fmt;
        return (outW > 0 && outH > 0);
    }

    D3DSURFACE_DESC desc;
    if (SUCCEEDED(pTex->GetLevelDesc(0, &desc)) && desc.Width > 0 && desc.Height > 0)
    {
        entry.tex = pTex;
        entry.w = desc.Width;
        entry.h = desc.Height;
        entry.fmt = desc.Format;
        outW = desc.Width;
        outH = desc.Height;
        if (outFmt) *outFmt = desc.Format;
        return true;
    }
    return false;
}

static bool GetTextureDimensionsCached(IDirect3DTexture9* pTex, UINT& outW, UINT& outH)
{
    return GetTextureInfoCached(pTex, outW, outH, nullptr);
}

static void ClearTexDimCache()
{
    for (int i = 0; i < TEX_DIM_CACHE_SIZE; ++i)
        s_texDimCache[i] = TexDimCacheEntry{};
}

// Recorded ID3DXFont glyph quad cache: eliminates repeated CPU Uniscribe shaping,
// 10-pass outline loops, and D3DXSprite overhead by replaying pre-built vertex spans.
struct RecordedGlyph
{
    IDirect3DTexture9* texture;
    RECT srcRect;
    D3DXVECTOR3 center;
    D3DXVECTOR3 pos;
    D3DCOLOR color;
    bool hasSrcRect;
    bool hasCenter;
    bool hasPos;
};

struct TextTexSpan
{
    IDirect3DTexture9* tex = nullptr;
    uint32_t offset = 0;
    uint32_t vertCount = 0;
};

struct TextDrawCacheSlot
{
    ID3DXFont* font = nullptr;
    int kind = -1; // 0 = Outline, 1 = Shadow, 2 = CrispOutline
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float outlineDist = 0.0f;
    DWORD color = 0;
    DWORD outlineColor = 0;
    DWORD format = 0;
    uint32_t lastUse = 0;
    char text[80] = { 0 };
    std::vector<TextTexSpan> spans;
    std::vector<HudTexVert> verts;
    bool valid = false;
};
static constexpr int TEXT_CACHE_SIZE = 256;
static TextDrawCacheSlot s_textDrawCache[TEXT_CACHE_SIZE];
static std::vector<RecordedGlyph> s_captureGlyphs;
static uint32_t s_textCacheClock = 0;

static void ReleaseSlotGlyphs(TextDrawCacheSlot& slot)
{
    for (const auto& sp : slot.spans)
    {
        if (sp.tex)
            sp.tex->Release();
    }
    slot.spans.clear();
    slot.verts.clear();
    slot.valid = false;
    slot.lastUse = 0;
}

static void ClearTextRenderCaches()
{
    ClearPendingTextBuckets();
    for (int i = 0; i < TEXT_CACHE_SIZE; ++i)
    {
        ReleaseSlotGlyphs(s_textDrawCache[i]);
        s_textDrawCache[i].font = nullptr;
        s_textDrawCache[i].text[0] = '\0';
    }
    for (int i = 0; i < MEASURE_CACHE_SIZE; ++i)
    {
        s_measureCache[i].font = nullptr;
        s_measureCache[i].text[0] = '\0';
    }
}

class GlyphCaptureSprite final : public ID3DXSprite
{
public:
    ID3DXSprite* target = nullptr;
    std::vector<RecordedGlyph>* recordOut = nullptr;
    bool aborted = false;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override
    {
        if (!ppvObj) return E_POINTER;
        static const GUID kIID_ID3DXSprite = { 0xba0b762d, 0x7d28, 0x43ec, { 0xb9, 0xdc, 0x2f, 0x84, 0x44, 0x3b, 0x06, 0x14 } };
        if (riid == IID_IUnknown || riid == kIID_ID3DXSprite)
        {
            *ppvObj = static_cast<ID3DXSprite*>(this);
            return S_OK;
        }
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE GetDevice(LPDIRECT3DDEVICE9* ppDevice) override
    {
        if (target) return target->GetDevice(ppDevice);
        if (!ppDevice) return E_POINTER;
        *ppDevice = s_activeRenderDevice;
        if (s_activeRenderDevice) { s_activeRenderDevice->AddRef(); return S_OK; }
        return E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetTransform(D3DXMATRIX* pTransform) override
    {
        return target ? target->GetTransform(pTransform) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE SetTransform(const D3DXMATRIX* pTransform) override
    {
        aborted = true;
        return target ? target->SetTransform(pTransform) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE SetWorldViewRH(const D3DXMATRIX* pWorld, const D3DXMATRIX* pView) override
    {
        aborted = true;
        return target ? target->SetWorldViewRH(pWorld, pView) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE SetWorldViewLH(const D3DXMATRIX* pWorld, const D3DXMATRIX* pView) override
    {
        aborted = true;
        return target ? target->SetWorldViewLH(pWorld, pView) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE Begin(DWORD Flags) override
    {
        aborted = true;
        return target ? target->Begin(Flags) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE Draw(LPDIRECT3DTEXTURE9 pTexture, const RECT* pSrcRect,
                                   const D3DXVECTOR3* pCenter, const D3DXVECTOR3* pPosition, D3DCOLOR Color) override
    {
        if (!aborted && recordOut && pTexture)
        {
            RecordedGlyph g{};
            g.texture = pTexture;
            if (pSrcRect) { g.hasSrcRect = true; g.srcRect = *pSrcRect; }
            if (pCenter)  { g.hasCenter = true;  g.center = *pCenter; }
            if (pPosition){ g.hasPos = true;     g.pos = *pPosition; }
            g.color = Color;
            recordOut->push_back(g);
        }
        return target ? target->Draw(pTexture, pSrcRect, pCenter, pPosition, Color) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE Flush() override
    {
        return target ? target->Flush() : S_OK;
    }
    HRESULT STDMETHODCALLTYPE End() override
    {
        aborted = true;
        return target ? target->End() : S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnLostDevice() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnResetDevice() override { return S_OK; }
};
static GlyphCaptureSprite s_captureSprite;

static void ReleaseCashDeltaTexture()
{
    if (s_pCashDeltaTex)
    {
        s_pCashDeltaTex->Release();
        s_pCashDeltaTex = nullptr;
    }
    s_cashDeltaTexKey.clear();
    s_cashDeltaTexW = 0;
    s_cashDeltaTexH = 0;
}

static bool EnsureCashDeltaTexture(IDirect3DDevice9* pDevice, const std::string& text, bool positive, int fontPx, float scale)
{
    if (!pDevice || text.empty()) return false;
    const int px = (std::max)(8, fontPx);
    std::string key = text + (positive ? "|+" : "|-") + "|" + std::to_string(px);
    if (s_pCashDeltaTex && s_cashDeltaTexKey == key)
        return true;

    ReleaseCashDeltaTexture();

    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc) return false;

    const char* fontName = ModuriFont::EnsureInterLoaded() ? "Inter" : "Segoe UI";
    HFONT hFont = CreateFontA(px, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, fontName);
    if (!hFont)
    {
        DeleteDC(hdc);
        return false;
    }

    HGDIOBJ oldFont = SelectObject(hdc, hFont);
    RECT rcMeas = { 0, 0, 0, 0 };
    DrawTextA(hdc, text.c_str(), static_cast<int>(text.size()), &rcMeas, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);

    const int pad = 5;
    const int textW = (std::max)(1L, rcMeas.right - rcMeas.left);
    const int textH = (std::max)(1L, rcMeas.bottom - rcMeas.top);
    const int texW = textW + pad * 2;
    const int texH = textH + pad * 2;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = texW;
    bmi.bmiHeader.biHeight = -texH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pDibBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &pDibBits, nullptr, 0);
    if (!hBmp || !pDibBits)
    {
        if (hBmp) DeleteObject(hBmp);
        SelectObject(hdc, oldFont);
        DeleteObject(hFont);
        DeleteDC(hdc);
        return false;
    }

    HGDIOBJ oldBmp = SelectObject(hdc, hBmp);
    memset(pDibBits, 0, static_cast<size_t>(texW) * static_cast<size_t>(texH) * 4);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    RECT rcDraw = { pad, pad, pad + textW + 2, pad + textH + 2 };
    DrawTextA(hdc, text.c_str(), static_cast<int>(text.size()), &rcDraw, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();

    IDirect3DTexture9* pTex = nullptr;
    if (SUCCEEDED(pDevice->CreateTexture(static_cast<UINT>(texW), static_cast<UINT>(texH), 1, 0,
                                         D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
    {
        D3DLOCKED_RECT lr = {};
        if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
        {
            const BYTE* srcPixels = static_cast<const BYTE*>(pDibBits);
            auto covAt = [&](int pxX, int pxY) -> float {
                if (pxX < 0 || pxX >= texW || pxY < 0 || pxY >= texH) return 0.0f;
                const BYTE* p = srcPixels + (pxY * texW + pxX) * 4;
                return static_cast<float>(p[1]) / 255.0f; // green channel == grayscale antialias coverage
            };

            const float fillR = positive ? 74.0f : 239.0f;
            const float fillG = positive ? 222.0f : 68.0f;
            const float fillB = positive ? 128.0f : 68.0f;

            BYTE* dstRows = static_cast<BYTE*>(lr.pBits);
            for (int y = 0; y < texH; ++y)
            {
                DWORD* dstRow = reinterpret_cast<DWORD*>(dstRows + y * lr.Pitch);
                for (int x = 0; x < texW; ++x)
                {
                    const float fillA = covAt(x, y);
                    float outMax = 0.0f;
                    // Smooth 1px outline kernel + subtle 2px bottom shadow
                    outMax = (std::max)(outMax, covAt(x - 1, y));
                    outMax = (std::max)(outMax, covAt(x + 1, y));
                    outMax = (std::max)(outMax, covAt(x, y - 1));
                    outMax = (std::max)(outMax, covAt(x, y + 1));
                    outMax = (std::max)(outMax, covAt(x - 1, y - 1) * 0.78f);
                    outMax = (std::max)(outMax, covAt(x + 1, y - 1) * 0.78f);
                    outMax = (std::max)(outMax, covAt(x - 1, y + 1) * 0.85f);
                    outMax = (std::max)(outMax, covAt(x + 1, y + 1) * 0.85f);
                    outMax = (std::max)(outMax, covAt(x, y - 2) * 0.35f);
                    outMax = (std::max)(outMax, covAt(x, y + 2) * 0.45f);
                    const float outA = std::clamp(outMax * 0.94f, 0.0f, 0.94f);

                    const float totalA = fillA + outA * (1.0f - fillA);
                    if (totalA <= 0.002f)
                    {
                        dstRow[x] = 0x00000000;
                    }
                    else
                    {
                        const BYTE r = static_cast<BYTE>(std::clamp((fillR * fillA) / totalA, 0.0f, 255.0f));
                        const BYTE g = static_cast<BYTE>(std::clamp((fillG * fillA) / totalA, 0.0f, 255.0f));
                        const BYTE b = static_cast<BYTE>(std::clamp((fillB * fillA) / totalA, 0.0f, 255.0f));
                        const BYTE a = static_cast<BYTE>(std::clamp(totalA * 255.0f, 0.0f, 255.0f));
                        dstRow[x] = D3DCOLOR_ARGB(a, r, g, b);
                    }
                }
            }
            pTex->UnlockRect(0);
            s_pCashDeltaTex = pTex;
            s_cashDeltaTexKey = key;
            s_cashDeltaTexW = texW;
            s_cashDeltaTexH = texH;
        }
        else
        {
            pTex->Release();
        }
    }

    (void)scale;
    SelectObject(hdc, oldBmp);
    DeleteObject(hBmp);
    SelectObject(hdc, oldFont);
    DeleteObject(hFont);
    DeleteDC(hdc);
    return s_pCashDeltaTex != nullptr;
}
IDirect3DTexture9* CardHud::s_pFistTextures[Config::NUM_FIST_STYLES] = { nullptr };
IDirect3DTexture9* CardHud::s_pCustomWeaponTextures[CardHud::MAX_CUSTOM_WEAPONS] = { nullptr };
bool CardHud::s_customWeaponChecked[CardHud::MAX_CUSTOM_WEAPONS] = { false };
IDirect3DTexture9* CardHud::s_pRpgMascotTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgMascotTextures[Config::NUM_RPG_MASCOT_STYLES] = { nullptr };
IDirect3DTexture9* CardHud::s_pRpgBorderTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgBorderTextures[Config::NUM_RPG_MASCOT_STYLES] = { nullptr };
IDirect3DTexture9* CardHud::s_pRpgMoonTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgMoonGoldTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgMoonCloudTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgSunTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgSunCloudTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgRainTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgCloudTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgFogTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgHeartTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgShieldTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgStarTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgCashTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgOxygenTexture = nullptr;
IDirect3DTexture9* CardHud::s_pRpgFistCleanTexture = nullptr;
IDirect3DTexture9* CardHud::s_pBoldAvatarCircleTex = nullptr;
IDirect3DTexture9* CardHud::s_pBoldGlassBoxTex = nullptr;
IDirect3DTexture9* CardHud::s_pBoldHeartTex = nullptr;
IDirect3DTexture9* CardHud::s_pBoldCashCoinTex = nullptr;
IDirect3DTexture9* CardHud::s_pBoldSoftGlowTex = nullptr;
bool CardHud::s_fontsLoaded = false;
float CardHud::s_lastLoadedFontScale = 0.0f;
bool CardHud::s_hooked = false;
BYTE CardHud::s_origPlayerInfoByte = 0;
BYTE CardHud::s_origWantedByte = 0;
static std::string s_liveClockTime = "";
static std::string s_liveClockSeconds = "";
static std::string s_liveClockDate = "";
static int s_liveClockMonth = 0;

static int ResolveDisplayMonth(const std::string& dateStr, DWORD nowTick)
{
    static std::string s_lastDate;
    static DWORD s_lastLocalCheckTick = 0;
    if (s_liveClockMonth >= 1 && s_liveClockMonth <= 12 && dateStr == s_lastDate &&
        (!dateStr.empty() || (s_lastLocalCheckTick != 0 && (nowTick - s_lastLocalCheckTick) < 60000)))
    {
        return s_liveClockMonth;
    }
    s_lastDate = dateStr;

    auto isDig = [](char c) { return c >= '0' && c <= '9'; };
    auto isSep = [](char c) { return c == '.' || c == '/' || c == '-'; };
    const size_t n = dateStr.size();
    int parsed = 0;
    // dd.mm.yyyy / dd/mm/yyyy / dd-mm-yyyy
    if (n >= 5 && isDig(dateStr[0]) && isDig(dateStr[1]) && isSep(dateStr[2]) && isDig(dateStr[3]) && isDig(dateStr[4]))
        parsed = (dateStr[3] - '0') * 10 + (dateStr[4] - '0');
    // yyyy-mm-dd / yyyy.mm.dd / yyyy/mm/dd
    else if (n >= 7 && isDig(dateStr[0]) && isDig(dateStr[1]) && isDig(dateStr[2]) && isDig(dateStr[3]) &&
             isSep(dateStr[4]) && isDig(dateStr[5]) && isDig(dateStr[6]))
        parsed = (dateStr[5] - '0') * 10 + (dateStr[6] - '0');

    if (parsed >= 1 && parsed <= 12)
        return parsed;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    s_lastLocalCheckTick = nowTick;
    return (st.wMonth >= 1 && st.wMonth <= 12) ? static_cast<int>(st.wMonth) : 11;
}
void CardHud::Initialize()
{
    Config::Load();
    PerfLog::RefreshEnabled();
    if (Config::IsEnabled())
        InstallHudHooks();
    SampUtils::InstallTextDrawHooks();
    SettingsMenu::Initialize();
    Log("[CardHUD] Initialized Modern GTA SA HUD. Scale: %.2f\n", Config::GetScale());
}
void CardHud::Update()
{
    if (!ModuriWelcome::IsDone())
        ModuriWelcome::Update(Config::GetIniPath().c_str());

    const bool enabled = Config::IsEnabled();
    if (!enabled)
    {
        if (s_hooked)
            RestoreHudHooks();
    }
    else if (!s_hooked)
    {
        InstallHudHooks();
    }

    static DWORD s_lastClockSyncTick = 0;
    const DWORD now = GetTickCount();
    if (s_lastClockSyncTick != 0 && (now - s_lastClockSyncTick) < 20)
        return;
    s_lastClockSyncTick = now;

    if (!enabled)
    {
        std::string dummyT, dummyD;
        SampUtils::GetAndSuppressServerClock(false, dummyT, dummyD);
        return;
    }

    SampUtils::GetServerClockComponents(Config::HideServerClock(), s_liveClockTime, s_liveClockSeconds, s_liveClockDate);
    s_liveClockMonth = ResolveDisplayMonth(s_liveClockDate, now);

    static std::string s_lastLoggedDesc;
    if (SampUtils::GetServerClockSourceInfo() != s_lastLoggedDesc)
    {
        s_lastLoggedDesc = SampUtils::GetServerClockSourceInfo();
        Log("[CardHUD] Clock source active: Server (%s) - '%s'\n",
            s_lastLoggedDesc.c_str(), s_liveClockTime.c_str());
    }
}
void CardHud::Shutdown()
{
    SettingsMenu::Shutdown();
    RestoreHudHooks();
    ReleaseFistTextures();
    ReleaseCustomWeaponTextures();
    ReleaseRpgTextures();
    ReleaseFonts();
    if (s_pCachedStateBlock) { s_pCachedStateBlock->Release(); s_pCachedStateBlock = nullptr; }
}
std::string CardHud::GetLiveClockTime()
{
    return s_liveClockTime;
}
std::string CardHud::GetLiveClockSeconds()
{
    return s_liveClockSeconds;
}
extern "C" __declspec(dllexport) int Moduri_GetFistStyle()
{
    return Config::GetFistStyle();
}

extern "C" __declspec(dllexport) void Moduri_SetFistStyle(int style)
{
    Config::SetFistStyle(std::clamp(style, 0, Config::NUM_FIST_STYLES - 1));
}

extern "C" __declspec(dllexport) int Moduri_GetRpgMascotStyle()
{
    return Config::GetRpgMascotStyle();
}

extern "C" __declspec(dllexport) void Moduri_SetRpgMascotStyle(int style)
{
    Config::SetRpgMascotStyle(std::clamp(style, 0, Config::NUM_RPG_MASCOT_STYLES - 1));
}

IDirect3DTexture9* CardHud::GetFistTexture(IDirect3DDevice9* pDevice, int style)
{
    EnsureFistTextures(pDevice);
    if (style < 0) style = Config::GetFistStyle();
    if (style < 0 || style >= Config::NUM_FIST_STYLES) style = 0;
    return s_pFistTextures[style];
}
static HRESULT LoadTextureCandidate(IDirect3DDevice9* pDevice, const char* relativeName, IDirect3DTexture9** ppTex)
{
    if (!pDevice || !ppTex || *ppTex) return S_OK;

    std::string modDir = Config::GetModuleDir();
    if (!modDir.empty())
    {
        char pMod[MAX_PATH];
        sprintf_s(pMod, "%s%s", modDir.c_str(), relativeName);
        if (SUCCEEDED(D3DXCreateTextureFromFileA(pDevice, pMod, ppTex)))
            return S_OK;

        sprintf_s(pMod, "%sCardHUD\\%s", modDir.c_str(), relativeName);
        if (SUCCEEDED(D3DXCreateTextureFromFileA(pDevice, pMod, ppTex)))
            return S_OK;
    }

    char exePath[MAX_PATH];
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    char* slash = strrchr(exePath, '\\');
    if (slash) *(slash + 1) = '\0';

    char pExe[MAX_PATH];
    sprintf_s(pExe, "%sCardHUD\\%s", exePath, relativeName);
    if (SUCCEEDED(D3DXCreateTextureFromFileA(pDevice, pExe, ppTex)))
        return S_OK;

    sprintf_s(pExe, "%s%s", exePath, relativeName);
    return D3DXCreateTextureFromFileA(pDevice, pExe, ppTex);
}

static bool s_fistTexturesEnsured = false;
static bool s_rpgTexturesEnsured = false;

void CardHud::EnsureFistTextures(IDirect3DDevice9* pDevice)
{
    if (!pDevice || s_fistTexturesEnsured) return;
    s_fistTexturesEnsured = true;
    const char* fileNames[Config::NUM_FIST_STYLES] = {
        "0_classic.png",
        "1_redfist.png",
        "2_combat.png",
        "3_punch.png",
        "4_splatter.png",
        "5_bloody.png",
        "winter_fist.png"
    };
    for (int i = 0; i < Config::NUM_FIST_STYLES; ++i)
    {
        if (s_pFistTextures[i]) continue;
        char fistRel[MAX_PATH];
        sprintf_s(fistRel, "fists\\%s", fileNames[i]);
        if (SUCCEEDED(LoadTextureCandidate(pDevice, fistRel, &s_pFistTextures[i])))
            continue;
        if (SUCCEEDED(LoadTextureCandidate(pDevice, fileNames[i], &s_pFistTextures[i])))
            continue;
        if (i == 6)
        {
            D3DXCreateTextureFromFileInMemoryEx(
                pDevice, kWinterFistPng, sizeof(kWinterFistPng),
                D3DX_DEFAULT, D3DX_DEFAULT, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                D3DX_FILTER_LINEAR, D3DX_FILTER_NONE, 0, nullptr, nullptr, &s_pFistTextures[i]);
        }
    }
}
void CardHud::ReleaseFistTextures()
{
    s_fistTexturesEnsured = false;
    for (int i = 0; i < Config::NUM_FIST_STYLES; ++i)
    {
        if (s_pFistTextures[i])
        {
            s_pFistTextures[i]->Release();
            s_pFistTextures[i] = nullptr;
        }
    }
}
void CardHud::EnsureCustomWeaponTextures(IDirect3DDevice9* pDevice, int weaponType)
{
    if (!pDevice || weaponType < 0 || weaponType >= MAX_CUSTOM_WEAPONS) return;
    if (s_customWeaponChecked[weaponType]) return;
    s_customWeaponChecked[weaponType] = true;

    char rel[MAX_PATH];
    sprintf_s(rel, "weapons\\%d.png", weaponType);
    LoadTextureCandidate(pDevice, rel, &s_pCustomWeaponTextures[weaponType]);
}
void CardHud::ReleaseCustomWeaponTextures()
{
    for (int i = 0; i < MAX_CUSTOM_WEAPONS; ++i)
    {
        if (s_pCustomWeaponTextures[i])
        {
            s_pCustomWeaponTextures[i]->Release();
            s_pCustomWeaponTextures[i] = nullptr;
        }
        s_customWeaponChecked[i] = false;
    }
}
IDirect3DTexture9* CardHud::GetGameWeaponTexture(int weaponType)
{
    if (weaponType <= 0) return nullptr;
    __try
    {
        CWeaponInfo* pInfo = CWeaponInfo::GetWeaponInfo(static_cast<eWeaponType>(weaponType), 1);
        if (!pInfo || pInfo->m_nModelId <= 0)
            return nullptr;
        CBaseModelInfo* pModel = CModelInfo::GetModelInfo(pInfo->m_nModelId);
        if (!pModel || pModel->m_nTxdIndex < 0)
            return nullptr;
        if (!CTxdStore::ms_pTxdPool)
            return nullptr;
        TxdDef* def = CTxdStore::ms_pTxdPool->GetAt(pModel->m_nTxdIndex);
        if (!def || !def->m_pRwDictionary)
            return nullptr;
        // In GTA SA, the weapon icon is named "icon" or "ICON"
        RwTexture* tex = RwTexDictionaryFindNamedTexture(def->m_pRwDictionary, "icon");
        if (!tex)
            tex = RwTexDictionaryFindNamedTexture(def->m_pRwDictionary, "ICON");
        if (!tex)
        {
            // Case-insensitive hash lookup fallback
            unsigned int key = plugin::CallAndReturn<unsigned int, 0x53CF70, unsigned int, const char*>(0, "ICON");
            tex = plugin::CallAndReturn<RwTexture*, 0x734E50, RwTexDictionary*, unsigned int>(def->m_pRwDictionary, key);
            if (!tex)
            {
                key = plugin::CallAndReturn<unsigned int, 0x53CF70, unsigned int, const char*>(0, "icon");
                tex = plugin::CallAndReturn<RwTexture*, 0x734E50, RwTexDictionary*, unsigned int>(def->m_pRwDictionary, key);
            }
        }
        if (!tex)
        {
            // Fallback: search for any texture with "icon" in its name
            RwTexture* found = nullptr;
            RwTexDictionaryForAllTextures(def->m_pRwDictionary, [](RwTexture* t, void* pData) -> RwTexture* {
                if (t && t->name)
                {
                    if (strstr(t->name, "icon") || strstr(t->name, "ICON"))
                    {
                        *reinterpret_cast<RwTexture**>(pData) = t;
                        return nullptr;
                    }
                }
                return t;
            }, &found);
            tex = found;
        }
        if (tex && tex->raster)
        {
            int extOffset = *reinterpret_cast<int*>(0xB4E9E0);
            if (extOffset <= 0 || extOffset > 256)
                extOffset = 0x30; // standard sizeof(RwRaster) in D3D9
            IDirect3DTexture9* pD3dTex = *reinterpret_cast<IDirect3DTexture9**>(reinterpret_cast<char*>(tex->raster) + extOffset);
            if (pD3dTex && !IsBadReadPtr(pD3dTex, sizeof(void*)))
            {
                return pD3dTex;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return nullptr;
}
IDirect3DTexture9* CardHud::GetWeaponTexture(IDirect3DDevice9* pDevice, CPlayerPed* pPed)
{
    if (!pPed)
        return GetFistTexture(pDevice, Config::GetFistStyle());
    CWeapon* pWeapon = pPed->GetWeapon();
    const int weaponType = pWeapon ? static_cast<int>(pWeapon->m_eWeaponType) : 0;
    if (weaponType <= 0)
    {
        return GetFistTexture(pDevice, Config::GetFistStyle());
    }
    // 1. Check custom override textures in CardHUD\weapons\<id>.png
    EnsureCustomWeaponTextures(pDevice, weaponType);
    if (weaponType >= 0 && weaponType < MAX_CUSTOM_WEAPONS && s_pCustomWeaponTextures[weaponType])
    {
        return s_pCustomWeaponTextures[weaponType];
    }
    // 2. Fetch from GTA SA weapon TXD via RenderWare
    IDirect3DTexture9* pGameWpnTex = GetGameWeaponTexture(weaponType);
    if (pGameWpnTex)
    {
        return pGameWpnTex;
    }
    // 3. Fallback to Fist texture if weapon icon not found or unloaded
    return GetFistTexture(pDevice, Config::GetFistStyle());
}
IDirect3DTexture9* CardHud::GetRpgMascotTexture(IDirect3DDevice9* pDevice, int style)
{
    EnsureRpgTextures(pDevice);
    if (style < 0) style = Config::GetRpgMascotStyle();
    if (style < 0 || style >= Config::NUM_RPG_MASCOT_STYLES) style = 0;
    if (s_pRpgMascotTextures[style]) return s_pRpgMascotTextures[style];
    if (s_pRpgMascotTextures[0]) return s_pRpgMascotTextures[0];
    return s_pRpgMascotTexture;
}
IDirect3DTexture9* CardHud::GetRpgBorderTexture(IDirect3DDevice9* pDevice, int style)
{
    EnsureRpgTextures(pDevice);
    if (style < 0) style = Config::GetRpgMascotStyle();
    if (style < 0 || style >= Config::NUM_RPG_MASCOT_STYLES) style = 0;
    if (s_pRpgBorderTextures[style]) return s_pRpgBorderTextures[style];
    if (s_pRpgBorderTextures[0]) return s_pRpgBorderTextures[0];
    if (s_pRpgBorderTexture) return s_pRpgBorderTexture;
    return GetRpgMascotTexture(pDevice, style);
}
IDirect3DTexture9* CardHud::GetRpgMoonTexture(IDirect3DDevice9* pDevice)
{
    EnsureRpgTextures(pDevice);
    return s_pRpgMoonTexture;
}
IDirect3DTexture9* CardHud::GetRpgSunTexture(IDirect3DDevice9* pDevice)
{
    EnsureRpgTextures(pDevice);
    return s_pRpgSunTexture;
}
IDirect3DTexture9* CardHud::GetCurrentWeatherTexture(IDirect3DDevice9* pDevice, int displayHour)
{
    EnsureRpgTextures(pDevice);

    // Month-based daylight hours (1=Jan .. 12=Dec): winter dark at 17:00, summer at 20:00.
    static constexpr int kSunriseHour[12] = { 8, 7, 6, 6, 6, 5, 6, 6, 7, 7, 7, 8 };
    static constexpr int kSunsetHour[12]  = { 17, 18, 18, 19, 20, 20, 20, 20, 19, 18, 17, 17 };
    int month = s_liveClockMonth;
    if (month < 1 || month > 12)
    {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        month = (st.wMonth >= 1 && st.wMonth <= 12) ? static_cast<int>(st.wMonth) : 11;
        s_liveClockMonth = month;
    }
    bool isDay = (displayHour >= kSunriseHour[month - 1] && displayHour < kSunsetHour[month - 1]);

    short gtaWeather = CWeather::NewWeatherType;
    float gtaRain    = CWeather::Rain;
    float gtaFog     = CWeather::Foggyness;
    float gtaSand    = CWeather::Sandstorm;
    float gtaClouds  = CWeather::CloudCoverage;

    // 1. Rain / Storm conditions (Weather 8 = SF Rain, 16 = Countryside Rain, or Rain float active)
    if (gtaWeather == WEATHER_RAINY_SF || gtaWeather == WEATHER_RAINY_COUNTRYSIDE || gtaRain > 0.05f)
    {
        return s_pRpgRainTexture;
    }

    // 2. Fog / Mist / Sandstorm conditions (Weather 9 = Foggy, 19 = Sandstorm, or Fog float active)
    if (gtaWeather == WEATHER_FOGGY_SF || gtaWeather == WEATHER_SANDSTORM_DESERT || gtaFog > 0.15f || gtaSand > 0.15f)
    {
        return s_pRpgFogTexture;
    }

    // 3. Overcast / Heavy Cloud conditions
    if (gtaClouds > 0.65f)
    {
        return s_pRpgCloudTexture;
    }

    // 4. Partly Cloudy conditions (Weather 4, 7, 12, 15, or clouds > 0.25f)
    if (gtaWeather == WEATHER_CLOUDY_LA || gtaWeather == WEATHER_CLOUDY_SF ||
        gtaWeather == WEATHER_CLOUDY_VEGAS || gtaWeather == WEATHER_CLOUDY_COUNTRYSIDE || gtaClouds > 0.25f)
    {
        if (isDay)
            return s_pRpgSunCloudTexture ? s_pRpgSunCloudTexture : s_pRpgCloudTexture;
        else
            return s_pRpgMoonCloudTexture ? s_pRpgMoonCloudTexture : s_pRpgCloudTexture;
    }

    // 5. Clear Sky conditions:
    if (isDay)
    {
        return s_pRpgSunTexture;
    }
    else
    {
        // At Night (e.g. 22:00):
        // In extra clear / starry weather (0 = Extra Sunny LA, 6 = Extra Sunny SF, 11 = Extra Sunny Vegas, 13 = Extra Sunny Country, 17 = Desert):
        // Display the Silver Moon with 3x Prominent Golden Stars!
        // In standard sunny / urban weather (1 = Sunny LA, 2/3 = Smog LA, 5 = Sunny SF, 10 = Sunny Vegas, 14 = Sunny Country):
        // Display the Warm Golden Crescent Moon!
        if (gtaWeather == WEATHER_EXTRASUNNY_LA || gtaWeather == WEATHER_EXTRASUNNY_SF ||
            gtaWeather == WEATHER_EXTRASUNNY_VEGAS || gtaWeather == WEATHER_EXTRASUNNY_COUNTRYSIDE ||
            gtaWeather == WEATHER_EXTRASUNNY_DESERT || gtaWeather == WEATHER_SUNNY_DESERT)
        {
            return s_pRpgMoonTexture; // Silver Moon with 3x Stars
        }
        else
        {
            return s_pRpgMoonGoldTexture ? s_pRpgMoonGoldTexture : s_pRpgMoonTexture; // Golden Crescent
        }
    }
}
void CardHud::EnsureRpgTextures(IDirect3DDevice9* pDevice)
{
    if (!pDevice || s_rpgTexturesEnsured) return;
    s_rpgTexturesEnsured = true;
    LoadTextureCandidate(pDevice, "rpg_mascot.png", &s_pRpgMascotTexture);
    for (int i = 0; i < Config::NUM_RPG_MASCOT_STYLES; ++i)
    {
        char rel[MAX_PATH];
        sprintf_s(rel, "rpg_mascot_%d.png", i + 1);
        LoadTextureCandidate(pDevice, rel, &s_pRpgMascotTextures[i]);
        if (!s_pRpgMascotTextures[i])
        {
            const unsigned char* memPtr = nullptr;
            unsigned int memSz = 0;
            if (i == 6) { memPtr = kWinterMascot7Png; memSz = kWinterMascot7PngSize; }
            else if (i == 7) { memPtr = kWinterMascot8Png; memSz = kWinterMascot8PngSize; }
            else if (i == 8) { memPtr = kWinterMascot9Png; memSz = kWinterMascot9PngSize; }
            if (memPtr && memSz > 0)
            {
                D3DXCreateTextureFromFileInMemoryEx(
                    pDevice, memPtr, memSz,
                    D3DX_DEFAULT, D3DX_DEFAULT, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                    D3DX_FILTER_LINEAR, D3DX_FILTER_NONE, 0, nullptr, nullptr, &s_pRpgMascotTextures[i]);
            }
        }
    }
    LoadTextureCandidate(pDevice, "rpg_mascot_border.png", &s_pRpgBorderTexture);
    for (int i = 0; i < Config::NUM_RPG_MASCOT_STYLES; ++i)
    {
        char rel[MAX_PATH];
        sprintf_s(rel, "rpg_mascot_border_%d.png", i + 1);
        LoadTextureCandidate(pDevice, rel, &s_pRpgBorderTextures[i]);
        if (!s_pRpgBorderTextures[i])
        {
            const unsigned char* memPtr = nullptr;
            unsigned int memSz = 0;
            if (i == 6) { memPtr = kWinterMascotBorder7Png; memSz = kWinterMascotBorder7PngSize; }
            else if (i == 7) { memPtr = kWinterMascotBorder8Png; memSz = kWinterMascotBorder8PngSize; }
            else if (i == 8) { memPtr = kWinterMascotBorder9Png; memSz = kWinterMascotBorder9PngSize; }
            if (memPtr && memSz > 0)
            {
                D3DXCreateTextureFromFileInMemoryEx(
                    pDevice, memPtr, memSz,
                    D3DX_DEFAULT, D3DX_DEFAULT, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                    D3DX_FILTER_LINEAR, D3DX_FILTER_NONE, 0, nullptr, nullptr, &s_pRpgBorderTextures[i]);
            }
        }
    }
    LoadTextureCandidate(pDevice, "rpg_moon.png", &s_pRpgMoonTexture);
    LoadTextureCandidate(pDevice, "rpg_moon_gold.png", &s_pRpgMoonGoldTexture);
    LoadTextureCandidate(pDevice, "rpg_moon_cloud.png", &s_pRpgMoonCloudTexture);
    LoadTextureCandidate(pDevice, "rpg_sun.png", &s_pRpgSunTexture);
    LoadTextureCandidate(pDevice, "rpg_sun_cloud.png", &s_pRpgSunCloudTexture);
    LoadTextureCandidate(pDevice, "rpg_rain.png", &s_pRpgRainTexture);
    LoadTextureCandidate(pDevice, "rpg_cloud.png", &s_pRpgCloudTexture);
    LoadTextureCandidate(pDevice, "rpg_fog.png", &s_pRpgFogTexture);
    LoadTextureCandidate(pDevice, "rpg_heart.png", &s_pRpgHeartTexture);
    LoadTextureCandidate(pDevice, "rpg_shield.png", &s_pRpgShieldTexture);
    LoadTextureCandidate(pDevice, "rpg_star.png", &s_pRpgStarTexture);
    LoadTextureCandidate(pDevice, "rpg_cash.png", &s_pRpgCashTexture);
    LoadTextureCandidate(pDevice, "rpg_oxygen.png", &s_pRpgOxygenTexture);
    LoadTextureCandidate(pDevice, "rpg_fist_clean.png", &s_pRpgFistCleanTexture);
}
static bool s_boldHudTexturesEnsured = false;
void CardHud::EnsureBoldHudTextures(IDirect3DDevice9* pDevice)
{
    if (!pDevice || s_boldHudTexturesEnsured) return;
    s_boldHudTexturesEnsured = true;

    auto smoothCov = [](float d, float w) -> float {
        return std::clamp(0.5f - d / w, 0.0f, 1.0f);
    };

    // 1. Supersampled AA dark-glass avatar circle (160x160 for logical 80x80, r=32, crisp thin ring, soft CSS drop shadow)
    {
        constexpr int W = 160, H = 160;
        IDirect3DTexture9* pTex = nullptr;
        if (SUCCEEDED(pDevice->CreateTexture(W, H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
        {
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
            {
                constexpr float cx = 40.0f, cy = 40.0f, R = 32.0f;
                for (int y = 0; y < H; ++y)
                {
                    DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch);
                    for (int x = 0; x < W; ++x)
                    {
                        float sumPmW = 0.0f, sumA = 0.0f;
                        for (int sy = 0; sy < 4; ++sy)
                        {
                            const float ly = (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f) * 0.5f;
                            const float dy = ly - cy;
                            const float dys = dy - 1.8f;
                            for (int sx = 0; sx < 4; ++sx)
                            {
                                const float lx = (static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f) * 0.5f;
                                const float dx = lx - cx;
                                const float d = sqrtf(dx * dx + dy * dy) - R;
                                const float ds = (std::max)(sqrtf(dx * dx + dys * dys) - R, 0.0f);

                                const float fillCov = smoothCov(d, 0.50f);
                                const float ringCov = smoothCov(fabsf(d) - 0.75f, 0.50f);
                                const float shA = 0.095f * expf(-(ds * ds) / 18.0f);

                                const float a0 = shA * (1.0f - fillCov);
                                const float a1 = 0.28f * fillCov;
                                const float a2 = 0.25f * ringCov;

                                const float a01 = a1 + a0 * (1.0f - a1);
                                const float aFinal = a2 + a01 * (1.0f - a2);
                                sumPmW += a2; // only ring has white RGB; fill & shadow are black
                                sumA += aFinal;
                            }
                        }
                        const float a = sumA * (1.0f / 16.0f);
                        const float pmW = sumPmW * (1.0f / 16.0f);
                        if (a <= 0.002f)
                        {
                            row[x] = 0x00000000;
                        }
                        else
                        {
                            const BYTE c = static_cast<BYTE>(std::clamp((pmW / a) * 255.0f, 0.0f, 255.0f));
                            const BYTE ab = static_cast<BYTE>(std::clamp(a * 255.0f, 0.0f, 255.0f));
                            row[x] = D3DCOLOR_ARGB(ab, c, c, c);
                        }
                    }
                }
                pTex->UnlockRect(0);
                s_pBoldAvatarCircleTex = pTex;
            }
            else
            {
                pTex->Release();
            }
        }
    }

    // 2. Supersampled AA dark-glass rounded tile (152x124 for logical 76x62, 60x46 rx=10 box, thin ring, soft CSS drop shadow)
    {
        constexpr int W = 152, H = 124;
        IDirect3DTexture9* pTex = nullptr;
        if (SUCCEEDED(pDevice->CreateTexture(W, H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
        {
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
            {
                auto sdRoundBox = [](float dx, float dy, float hx, float hy, float r) -> float {
                    const float qx = fabsf(dx) - (hx - r);
                    const float qy = fabsf(dy) - (hy - r);
                    const float ox = (std::max)(qx, 0.0f);
                    const float oy = (std::max)(qy, 0.0f);
                    return sqrtf(ox * ox + oy * oy) + (std::min)((std::max)(qx, qy), 0.0f) - r;
                };
                constexpr float cx = 38.0f, cy = 31.0f, hx = 30.0f, hy = 23.0f, rx = 10.0f;
                for (int y = 0; y < H; ++y)
                {
                    DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch);
                    for (int x = 0; x < W; ++x)
                    {
                        float sumPmW = 0.0f, sumA = 0.0f;
                        for (int sy = 0; sy < 4; ++sy)
                        {
                            const float ly = (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f) * 0.5f;
                            const float dy = ly - cy;
                            for (int sx = 0; sx < 4; ++sx)
                            {
                                const float lx = (static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f) * 0.5f;
                                const float dx = lx - cx;
                                const float d = sdRoundBox(dx, dy, hx, hy, rx);
                                const float ds = (std::max)(sdRoundBox(dx, dy - 1.8f, hx, hy, rx), 0.0f);

                                const float fillCov = smoothCov(d, 0.50f);
                                const float ringCov = smoothCov(fabsf(d) - 0.50f, 0.45f);
                                const float shA = 0.090f * expf(-(ds * ds) / 18.0f);

                                const float a0 = shA * (1.0f - fillCov);
                                const float a1 = 0.28f * fillCov;
                                const float a2 = 0.14f * ringCov;

                                const float a01 = a1 + a0 * (1.0f - a1);
                                const float aFinal = a2 + a01 * (1.0f - a2);
                                sumPmW += a2;
                                sumA += aFinal;
                            }
                        }
                        const float a = sumA * (1.0f / 16.0f);
                        const float pmW = sumPmW * (1.0f / 16.0f);
                        if (a <= 0.002f)
                        {
                            row[x] = 0x00000000;
                        }
                        else
                        {
                            const BYTE c = static_cast<BYTE>(std::clamp((pmW / a) * 255.0f, 0.0f, 255.0f));
                            const BYTE ab = static_cast<BYTE>(std::clamp(a * 255.0f, 0.0f, 255.0f));
                            row[x] = D3DCOLOR_ARGB(ab, c, c, c);
                        }
                    }
                }
                pTex->UnlockRect(0);
                s_pBoldGlassBoxTex = pTex;
            }
            else
            {
                pTex->Release();
            }
        }
    }

    // 3. Analytic SDF heart (128x128 mipmapped, pure white RGB so vertex tinting is clean & fringe-free)
    {
        constexpr int S = 128;
        IDirect3DTexture9* pTex = nullptr;
        if (SUCCEEDED(pDevice->CreateTexture(S, S, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
        {
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
            {
                auto sdHeart = [](float x, float y) -> float {
                    x = fabsf(x);
                    if (y + x > 1.0f)
                    {
                        const float dx = x - 0.25f, dy = y - 0.75f;
                        return sqrtf(dx * dx + dy * dy) - 0.35355339f;
                    }
                    const float d1 = x * x + (y - 1.0f) * (y - 1.0f);
                    const float m = 0.5f * (std::max)(x + y, 0.0f);
                    const float d2 = (x - m) * (x - m) + (y - m) * (y - m);
                    const float d = sqrtf((std::min)(d1, d2));
                    return (x - y < 0.0f) ? -d : d;
                };
                // Map 128x128 to heart coordinates: span ~1.44 -> heart (1.207 wide x 1.104 tall) fills ~84% width
                constexpr float span = 1.44f;
                const float invS = span / static_cast<float>(S);
                const float aaW = invS * 1.2f;
                for (int y = 0; y < S; ++y)
                {
                    DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch);
                    for (int x = 0; x < S; ++x)
                    {
                        float cov = 0.0f;
                        for (int sy = 0; sy < 4; ++sy)
                        {
                            const float py = (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f);
                            const float hy = 0.552f + (static_cast<float>(S) * 0.5f - py) * invS;
                            for (int sx = 0; sx < 4; ++sx)
                            {
                                const float px = (static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f);
                                const float hx = (px - static_cast<float>(S) * 0.5f) * invS;
                                cov += smoothCov(sdHeart(hx, hy), aaW);
                            }
                        }
                        const BYTE a = static_cast<BYTE>(std::clamp((cov * (1.0f / 16.0f)) * 255.0f, 0.0f, 255.0f));
                        row[x] = D3DCOLOR_ARGB(a, 255, 255, 255);
                    }
                }
                pTex->UnlockRect(0);
                D3DXFilterTexture(pTex, nullptr, 0, D3DX_FILTER_TRIANGLE);
                s_pBoldHeartTex = pTex;
            }
            else
            {
                pTex->Release();
            }
        }
    }

    // 4. Crisp 128x128 white coin with optically-centered bold dark '$' (mipmapped, zero dark outer fringe)
    {
        constexpr int S = 128;
        HDC hdc = CreateCompatibleDC(nullptr);
        if (hdc)
        {
            HFONT hFont = CreateFontA(-80, 0, 0, 0, FW_BLACK, FALSE, FALSE, FALSE,
                                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                      ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = S;
            bmi.bmiHeader.biHeight = -S;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void* pBits = nullptr;
            HBITMAP hBmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
            if (hFont && hBmp && pBits)
            {
                HGDIOBJ oldF = SelectObject(hdc, hFont);
                HGDIOBJ oldB = SelectObject(hdc, hBmp);
                memset(pBits, 0, S * S * 4);
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, RGB(255, 255, 255));
                RECT rc = { 0, 0, S, S };
                DrawTextA(hdc, "$", 1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                GdiFlush();

                const BYTE* src = static_cast<const BYTE*>(pBits);
                int minX = S, maxX = -1, minY = S, maxY = -1;
                for (int y = 0; y < S; ++y)
                {
                    for (int x = 0; x < S; ++x)
                    {
                        if (src[(y * S + x) * 4 + 1] > 12)
                        {
                            if (x < minX) minX = x;
                            if (x > maxX) maxX = x;
                            if (y < minY) minY = y;
                            if (y > maxY) maxY = y;
                        }
                    }
                }
                const float gCx = (maxX >= minX) ? (static_cast<float>(minX + maxX) * 0.5f) : (S * 0.5f);
                const float gCy = (maxY >= minY) ? (static_cast<float>(minY + maxY) * 0.5f) : (S * 0.5f);
                const float shiftX = gCx - (static_cast<float>(S) * 0.5f - 0.5f);
                const float shiftY = gCy - (static_cast<float>(S) * 0.5f - 0.5f);

                auto sampleGlyph = [&](float fx, float fy) -> float {
                    const int x0 = static_cast<int>(floorf(fx));
                    const int y0 = static_cast<int>(floorf(fy));
                    const float tx = fx - static_cast<float>(x0);
                    const float ty = fy - static_cast<float>(y0);
                    auto at = [&](int ix, int iy) -> float {
                        if (ix < 0 || ix >= S || iy < 0 || iy >= S) return 0.0f;
                        return static_cast<float>(src[(iy * S + ix) * 4 + 1]) / 255.0f;
                    };
                    const float a00 = at(x0, y0), a10 = at(x0 + 1, y0);
                    const float a01 = at(x0, y0 + 1), a11 = at(x0 + 1, y0 + 1);
                    return (a00 * (1.0f - tx) + a10 * tx) * (1.0f - ty) +
                           (a01 * (1.0f - tx) + a11 * tx) * ty;
                };

                IDirect3DTexture9* pTex = nullptr;
                if (SUCCEEDED(pDevice->CreateTexture(S, S, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
                {
                    D3DLOCKED_RECT lr{};
                    if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
                    {
                        constexpr float R = 56.0f;
                        const float halfS = static_cast<float>(S) * 0.5f;
                        for (int y = 0; y < S; ++y)
                        {
                            DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch);
                            for (int x = 0; x < S; ++x)
                            {
                                float cCov = 0.0f;
                                for (int sy = 0; sy < 4; ++sy)
                                {
                                    const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f - halfS;
                                    for (int sx = 0; sx < 4; ++sx)
                                    {
                                        const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f - halfS;
                                        cCov += smoothCov(sqrtf(px * px + py * py) - R, 1.0f);
                                    }
                                }
                                cCov *= (1.0f / 16.0f);
                                const float gCov = (cCov > 0.01f) ? sampleGlyph(static_cast<float>(x) + shiftX, static_cast<float>(y) + shiftY) : 0.0f;
                                // White coin (#FFFFFF) with dark '$' (#111111); outside circle stays white RGB for clean mipmaps
                                const float v = 255.0f * (1.0f - gCov) + 17.0f * gCov;
                                const BYTE ch = static_cast<BYTE>(std::clamp(v, 0.0f, 255.0f));
                                const BYTE ab = static_cast<BYTE>(std::clamp(cCov * 255.0f, 0.0f, 255.0f));
                                row[x] = D3DCOLOR_ARGB(ab, ch, ch, ch);
                            }
                        }
                        pTex->UnlockRect(0);
                        D3DXFilterTexture(pTex, nullptr, 0, D3DX_FILTER_TRIANGLE);
                        s_pBoldCashCoinTex = pTex;
                    }
                    else
                    {
                        pTex->Release();
                    }
                }
                SelectObject(hdc, oldB);
                SelectObject(hdc, oldF);
            }
            if (hBmp) DeleteObject(hBmp);
            if (hFont) DeleteObject(hFont);
            DeleteDC(hdc);
        }
    }

    // 5. Soft Gaussian 3-slice bar drop-shadow texture (64x64: u=0..0.5 left fade, u=0.5 center strip, u=0.5..1 right fade)
    {
        constexpr int W = 64, H = 64;
        IDirect3DTexture9* pTex = nullptr;
        if (SUCCEEDED(pDevice->CreateTexture(W, H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &pTex, nullptr)) && pTex)
        {
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(pTex->LockRect(0, &lr, nullptr, 0)))
            {
                constexpr float cx = W * 0.5f, cy = H * 0.5f;
                constexpr float hy = 12.0f; // vertical flat core half-height (24px of 64px), 20px Gaussian fade top & bottom
                constexpr float sigma = 6.5f;
                for (int y = 0; y < H; ++y)
                {
                    DWORD* row = reinterpret_cast<DWORD*>(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch);
                    const float dy = fabsf((static_cast<float>(y) + 0.5f) - cy);
                    const float oy = (std::max)(dy - hy, 0.0f);
                    for (int x = 0; x < W; ++x)
                    {
                        const float ox = fabsf((static_cast<float>(x) + 0.5f) - cx);
                        const float d = sqrtf(ox * ox + oy * oy);
                        float a = expf(-(d * d) / (2.0f * sigma * sigma));
                        // Guarantee exact 0 on border pixels so CLAMP never bleeds
                        if (x == 0 || x == W - 1 || y == 0 || y == H - 1) a = 0.0f;
                        const BYTE ab = static_cast<BYTE>(std::clamp(a * 255.0f, 0.0f, 255.0f));
                        row[x] = D3DCOLOR_ARGB(ab, 0, 0, 0);
                    }
                }
                pTex->UnlockRect(0);
                s_pBoldSoftGlowTex = pTex;
            }
            else
            {
                pTex->Release();
            }
        }
    }
}
void CardHud::ReleaseRpgTextures()
{
    s_rpgTexturesEnsured = false;
    if (s_pRpgMascotTexture) { s_pRpgMascotTexture->Release(); s_pRpgMascotTexture = nullptr; }
    for (int i = 0; i < Config::NUM_RPG_MASCOT_STYLES; ++i)
    {
        if (s_pRpgMascotTextures[i]) { s_pRpgMascotTextures[i]->Release(); s_pRpgMascotTextures[i] = nullptr; }
    }
    if (s_pRpgBorderTexture) { s_pRpgBorderTexture->Release(); s_pRpgBorderTexture = nullptr; }
    for (int i = 0; i < Config::NUM_RPG_MASCOT_STYLES; ++i)
    {
        if (s_pRpgBorderTextures[i]) { s_pRpgBorderTextures[i]->Release(); s_pRpgBorderTextures[i] = nullptr; }
    }
    if (s_pRpgMoonTexture)      { s_pRpgMoonTexture->Release();      s_pRpgMoonTexture = nullptr; }
    if (s_pRpgMoonGoldTexture)  { s_pRpgMoonGoldTexture->Release();  s_pRpgMoonGoldTexture = nullptr; }
    if (s_pRpgMoonCloudTexture) { s_pRpgMoonCloudTexture->Release(); s_pRpgMoonCloudTexture = nullptr; }
    if (s_pRpgSunTexture)       { s_pRpgSunTexture->Release();       s_pRpgSunTexture = nullptr; }
    if (s_pRpgSunCloudTexture)  { s_pRpgSunCloudTexture->Release();  s_pRpgSunCloudTexture = nullptr; }
    if (s_pRpgRainTexture)   { s_pRpgRainTexture->Release();   s_pRpgRainTexture = nullptr; }
    if (s_pRpgCloudTexture)  { s_pRpgCloudTexture->Release();  s_pRpgCloudTexture = nullptr; }
    if (s_pRpgFogTexture)    { s_pRpgFogTexture->Release();    s_pRpgFogTexture = nullptr; }
    if (s_pRpgHeartTexture)  { s_pRpgHeartTexture->Release();  s_pRpgHeartTexture = nullptr; }
    if (s_pRpgShieldTexture) { s_pRpgShieldTexture->Release(); s_pRpgShieldTexture = nullptr; }
    if (s_pRpgStarTexture)   { s_pRpgStarTexture->Release();   s_pRpgStarTexture = nullptr; }
    if (s_pRpgCashTexture)      { s_pRpgCashTexture->Release();      s_pRpgCashTexture = nullptr; }
    if (s_pRpgOxygenTexture)    { s_pRpgOxygenTexture->Release();    s_pRpgOxygenTexture = nullptr; }
    if (s_pRpgFistCleanTexture) { s_pRpgFistCleanTexture->Release(); s_pRpgFistCleanTexture = nullptr; }
    s_boldHudTexturesEnsured = false;
    if (s_pBoldAvatarCircleTex) { s_pBoldAvatarCircleTex->Release(); s_pBoldAvatarCircleTex = nullptr; }
    if (s_pBoldGlassBoxTex)     { s_pBoldGlassBoxTex->Release();     s_pBoldGlassBoxTex = nullptr; }
    if (s_pBoldHeartTex)        { s_pBoldHeartTex->Release();        s_pBoldHeartTex = nullptr; }
    if (s_pBoldCashCoinTex)     { s_pBoldCashCoinTex->Release();     s_pBoldCashCoinTex = nullptr; }
    if (s_pBoldSoftGlowTex)     { s_pBoldSoftGlowTex->Release();     s_pBoldSoftGlowTex = nullptr; }
}
void CardHud::InstallHudHooks()
{
    if (s_hooked) return;
    DWORD oldProtect;
    // Patch CHud::DrawPlayerInfo (0x0058EAF0) with RET (0xC3)
    if (VirtualProtect(reinterpret_cast<void*>(0x0058EAF0), 1, PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        s_origPlayerInfoByte = *reinterpret_cast<BYTE*>(0x0058EAF0);
        *reinterpret_cast<BYTE*>(0x0058EAF0) = 0xC3;
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(0x0058EAF0), 1);
        VirtualProtect(reinterpret_cast<void*>(0x0058EAF0), 1, oldProtect, &oldProtect);
    }
    // Patch CHud::DrawWanted (0x0058D9A0) with RET (0xC3) to completely hide native wanted stars
    if (VirtualProtect(reinterpret_cast<void*>(0x0058D9A0), 1, PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        s_origWantedByte = *reinterpret_cast<BYTE*>(0x0058D9A0);
        *reinterpret_cast<BYTE*>(0x0058D9A0) = 0xC3;
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(0x0058D9A0), 1);
        VirtualProtect(reinterpret_cast<void*>(0x0058D9A0), 1, oldProtect, &oldProtect);
    }
    s_hooked = true;
}
void CardHud::RestoreHudHooks()
{
    if (!s_hooked) return;
    DWORD oldProtect;
    if (VirtualProtect(reinterpret_cast<void*>(0x0058EAF0), 1, PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        *reinterpret_cast<BYTE*>(0x0058EAF0) = s_origPlayerInfoByte;
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(0x0058EAF0), 1);
        VirtualProtect(reinterpret_cast<void*>(0x0058EAF0), 1, oldProtect, &oldProtect);
    }
    if (VirtualProtect(reinterpret_cast<void*>(0x0058D9A0), 1, PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        *reinterpret_cast<BYTE*>(0x0058D9A0) = s_origWantedByte;
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(0x0058D9A0), 1);
        VirtualProtect(reinterpret_cast<void*>(0x0058D9A0), 1, oldProtect, &oldProtect);
    }
    s_hooked = false;
}
void CardHud::EnsureFonts(IDirect3DDevice9* pDevice, UINT viewportHeight)
{
    if (!pDevice) return;
    if (viewportHeight == 0)
    {
        D3DVIEWPORT9 vp{};
        pDevice->GetViewport(&vp);
        viewportHeight = vp.Height;
    }
    const float resScale = (viewportHeight > 0) ? (static_cast<float>(viewportHeight) / 1080.0f) : 1.0f;
    const float scale = Config::GetScale() * resScale;
    static float s_lastLoadedResScale = 0.0f;

    if (s_fontsLoaded && fabs(s_lastLoadedFontScale - scale) >= 0.005f)
    {
        FlushTextBatch();
        ClearTextRenderCaches();
        releaseEssentialFonts();
        if (s_pFontClock)      { s_pFontClock->Release();      s_pFontClock = nullptr; }
        if (s_pFontDate)       { s_pFontDate->Release();       s_pFontDate = nullptr; }
        if (s_pFontMoney)      { s_pFontMoney->Release();      s_pFontMoney = nullptr; }
        if (s_pFontWeaponClip) { s_pFontWeaponClip->Release(); s_pFontWeaponClip = nullptr; }
        if (s_pFontLabel)      { s_pFontLabel->Release();      s_pFontLabel = nullptr; }
        if (s_pFontMetaVal)    { s_pFontMetaVal->Release();    s_pFontMetaVal = nullptr; }
        if (s_pFontSmall)      { s_pFontSmall->Release();      s_pFontSmall = nullptr; }
        if (s_pFontBoldTime)   { s_pFontBoldTime->Release();   s_pFontBoldTime = nullptr; }
        if (s_pFontBoldCash)   { s_pFontBoldCash->Release();   s_pFontBoldCash = nullptr; }
        if (s_pFontBoldHp)     { s_pFontBoldHp->Release();     s_pFontBoldHp = nullptr; }
        if (s_pFontBoldInfo)   { s_pFontBoldInfo->Release();   s_pFontBoldInfo = nullptr; }
        if (s_pFontBoldMicro)  { s_pFontBoldMicro->Release();  s_pFontBoldMicro = nullptr; }
        ReleaseCashDeltaTexture();
        s_fontsLoaded = false;
    }

    if (fabs(s_lastLoadedResScale - resScale) >= 0.005f)
    {
        FlushTextBatch();
        ClearTextRenderCaches();
        for (int i = 0; i < 3; ++i)
        {
            if (s_pFontFps[i]) { s_pFontFps[i]->Release(); s_pFontFps[i] = nullptr; }
        }
        s_lastLoadedResScale = resScale;
    }

    static bool fontRegistered = false;
    if (!fontRegistered)
    {
        fontRegistered = ModuriFont::EnsureInterLoaded();
    }
    const char* fontName = fontRegistered ? "Inter" : "Segoe UI";
    const int hudStyle = Config::GetHudStyle();

    if (!s_fontsLoaded)
    {
        const int hWeaponClip = static_cast<int>(roundf(16.0f * scale));
        D3DXCreateFontA(pDevice, hWeaponClip, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontName, &s_pFontWeaponClip);
        const int hLabel = static_cast<int>(roundf(14.5f * scale));
        D3DXCreateFontA(pDevice, hLabel, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontName, &s_pFontLabel);
        const int hMetaVal = static_cast<int>(roundf(21.0f * scale));
        D3DXCreateFontA(pDevice, hMetaVal, 0, FW_EXTRABOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontName, &s_pFontMetaVal);
        const int hSmall = static_cast<int>(roundf(13.0f * scale));
        D3DXCreateFontA(pDevice, hSmall, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontName, &s_pFontSmall);
        if (s_pFontSmall)
            s_pFontSmall->PreloadText("0123456789+-$.Cash% Wantedscdein:mru", -1);
        if (s_pFontLabel)
            s_pFontLabel->PreloadText("0123456789+-$.Cash% Wantedscdein:mru", -1);
        if (s_pFontMetaVal)
            s_pFontMetaVal->PreloadText("0123456789+-$.ID#Players/TIME:", -1);
        s_lastLoadedFontScale = scale;
        s_fontsLoaded = true;
    }

    if (hudStyle != 3 && (!s_pFontClock || !s_pFontDate || !s_pFontMoney))
    {
        const int hClock = static_cast<int>(roundf(38.0f * scale));
        const int hDate  = static_cast<int>(roundf(15.0f * scale));
        const int hMoney = static_cast<int>(roundf(34.0f * scale));
        if (!s_pFontClock)
        {
            D3DXCreateFontA(pDevice, hClock, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                fontName, &s_pFontClock);
            if (!s_pFontClock)
            {
                D3DXCreateFontA(pDevice, hClock, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                    "Segoe UI Black", &s_pFontClock);
            }
        }
        if (!s_pFontDate)
        {
            D3DXCreateFontA(pDevice, hDate, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                fontName, &s_pFontDate);
        }
        if (!s_pFontMoney)
        {
            D3DXCreateFontA(pDevice, hMoney, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                fontName, &s_pFontMoney);
            if (!s_pFontMoney)
            {
                D3DXCreateFontA(pDevice, hMoney, 0, FW_BLACK, 1, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                    "Segoe UI Black", &s_pFontMoney);
            }
        }
    }

    if (hudStyle == 5)
    {
        const int sizes[] = {42, 34, 21, 21, 19, 18};
        const float k = essentialScale(float(viewportHeight));
        for (int i = 0; i < 6; ++i)
            if (!essentialFonts[i])
                D3DXCreateFontA(pDevice, -std::max(9, int(roundf(k * sizes[i]))), 0,
                    (i == 3 || i == 5) && k >= .8f ? FW_NORMAL : FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                    "Arial", &essentialFonts[i]);
    }
    if (hudStyle == 4 && (!s_pFontBoldTime || !s_pFontBoldCash || !s_pFontBoldHp || !s_pFontBoldInfo || !s_pFontBoldMicro))
    {
        const float boldS = 0.92f * scale;
        const int hTime  = -(std::max)(1, static_cast<int>(roundf(35.0f * boldS)));
        const int hCash  = -(std::max)(1, static_cast<int>(roundf(25.5f * boldS)));
        const int hHp    = -(std::max)(1, static_cast<int>(roundf(15.5f * boldS)));
        const int hInfo  = -(std::max)(1, static_cast<int>(roundf(13.0f * boldS)));
        const int hMicro = -(std::max)(1, static_cast<int>(roundf(9.5f  * boldS)));
        if (!s_pFontBoldTime)
            D3DXCreateFontA(pDevice, hTime, 0, FW_EXTRABOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pFontBoldTime);
        if (!s_pFontBoldCash)
            D3DXCreateFontA(pDevice, hCash, 0, FW_EXTRABOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pFontBoldCash);
        if (!s_pFontBoldHp)
            D3DXCreateFontA(pDevice, hHp, 0, FW_EXTRABOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pFontBoldHp);
        if (!s_pFontBoldInfo)
            D3DXCreateFontA(pDevice, hInfo, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pFontBoldInfo);
        if (!s_pFontBoldMicro)
            D3DXCreateFontA(pDevice, hMicro, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pFontBoldMicro);
    }

    if (Config::ShowFPS())
    {
        const int fpsIdx = std::clamp(Config::GetFpsSize(), 0, 2);
        if (!s_pFontFps[fpsIdx])
        {
            static bool fpsFontRegistered = false;
            if (!fpsFontRegistered)
            {
                fpsFontRegistered = ModuriFpsFont::EnsureSairaLoaded();
            }
            const char* fpsFontName = fpsFontRegistered ? "Saira SemiCondensed Medium" : "Bahnschrift";
            const float fpsBasePx[3] = { 24.0f, 28.5f, 34.0f };
            const int hFps = (std::max)(10, static_cast<int>(roundf(fpsBasePx[fpsIdx] * resScale)));
            D3DXCreateFontA(pDevice, hFps, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                fpsFontName, &s_pFontFps[fpsIdx]);
            if (!s_pFontFps[fpsIdx])
            {
                D3DXCreateFontA(pDevice, hFps, 0, FW_MEDIUM, 1, FALSE, DEFAULT_CHARSET,
                    OUT_DEFAULT_PRECIS, CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                    "Segoe UI", &s_pFontFps[fpsIdx]);
            }
            if (s_pFontFps[fpsIdx])
                s_pFontFps[fpsIdx]->PreloadText("0123456789 FPS", -1);
        }
    }

    // Shared text sprite — created once and reused for batching all DrawTextA
    if (!s_pTextSprite)
        D3DXCreateSprite(pDevice, &s_pTextSprite);
}
void CardHud::ReleaseFonts()
{
    FlushTextBatch();
    ClearTextRenderCaches();
    ClearTexDimCache();
    releaseEssentialFonts();
    if (s_pFontClock)      { s_pFontClock->Release();      s_pFontClock = nullptr; }
    if (s_pFontDate)       { s_pFontDate->Release();       s_pFontDate = nullptr; }
    if (s_pFontMoney)      { s_pFontMoney->Release();      s_pFontMoney = nullptr; }
    if (s_pFontWeaponClip) { s_pFontWeaponClip->Release(); s_pFontWeaponClip = nullptr; }
    if (s_pFontLabel)      { s_pFontLabel->Release();      s_pFontLabel = nullptr; }
    if (s_pFontMetaVal)    { s_pFontMetaVal->Release();    s_pFontMetaVal = nullptr; }
    if (s_pFontSmall)      { s_pFontSmall->Release();      s_pFontSmall = nullptr; }
    if (s_pFontBoldTime)   { s_pFontBoldTime->Release();   s_pFontBoldTime = nullptr; }
    if (s_pFontBoldCash)   { s_pFontBoldCash->Release();   s_pFontBoldCash = nullptr; }
    if (s_pFontBoldHp)     { s_pFontBoldHp->Release();     s_pFontBoldHp = nullptr; }
    if (s_pFontBoldInfo)   { s_pFontBoldInfo->Release();   s_pFontBoldInfo = nullptr; }
    if (s_pFontBoldMicro)  { s_pFontBoldMicro->Release();  s_pFontBoldMicro = nullptr; }
    for (int i = 0; i < 3; ++i)
    {
        if (s_pFontFps[i]) { s_pFontFps[i]->Release(); s_pFontFps[i] = nullptr; }
    }
    ReleaseCashDeltaTexture();
    if (s_pTextSprite) { s_pTextSprite->Release(); s_pTextSprite = nullptr; }
    s_textBatchActive = false;
    s_legacySpriteActive = false;
    s_fontsLoaded = false;
    s_lastLoadedFontScale = 0.0f;
}
void CardHud::OnLostDevice()
{
    s_textBatchActive = false;
    s_legacySpriteActive = false;
    ClearTextRenderCaches();
    ClearTexDimCache();
    for (auto f : essentialFonts) if (f) f->OnLostDevice();
    if (s_pFontClock)      s_pFontClock->OnLostDevice();
    if (s_pFontDate)       s_pFontDate->OnLostDevice();
    if (s_pFontMoney)      s_pFontMoney->OnLostDevice();
    if (s_pFontWeaponClip) s_pFontWeaponClip->OnLostDevice();
    if (s_pFontLabel)      s_pFontLabel->OnLostDevice();
    if (s_pFontMetaVal)    s_pFontMetaVal->OnLostDevice();
    if (s_pFontSmall)      s_pFontSmall->OnLostDevice();
    if (s_pFontBoldTime)   s_pFontBoldTime->OnLostDevice();
    if (s_pFontBoldCash)   s_pFontBoldCash->OnLostDevice();
    if (s_pFontBoldHp)     s_pFontBoldHp->OnLostDevice();
    if (s_pFontBoldInfo)   s_pFontBoldInfo->OnLostDevice();
    if (s_pFontBoldMicro)  s_pFontBoldMicro->OnLostDevice();
    for (int i = 0; i < 3; ++i)
    {
        if (s_pFontFps[i]) s_pFontFps[i]->OnLostDevice();
    }
    ReleaseFistTextures();
    ReleaseCustomWeaponTextures();
    ReleaseRpgTextures();
    if (s_pTextSprite) s_pTextSprite->OnLostDevice();
    if (s_pCachedStateBlock) { s_pCachedStateBlock->Release(); s_pCachedStateBlock = nullptr; }
    SettingsMenu::OnLostDevice();
}
void CardHud::OnResetDevice()
{
    s_textBatchActive = false;
    s_legacySpriteActive = false;
    ClearTextRenderCaches();
    ClearTexDimCache();
    for (auto f : essentialFonts) if (f) f->OnResetDevice();
    if (s_pFontClock)      s_pFontClock->OnResetDevice();
    if (s_pFontDate)       s_pFontDate->OnResetDevice();
    if (s_pFontMoney)      s_pFontMoney->OnResetDevice();
    if (s_pFontWeaponClip) s_pFontWeaponClip->OnResetDevice();
    if (s_pFontLabel)      s_pFontLabel->OnResetDevice();
    if (s_pFontMetaVal)    s_pFontMetaVal->OnResetDevice();
    if (s_pFontSmall)      s_pFontSmall->OnResetDevice();
    if (s_pFontBoldTime)   s_pFontBoldTime->OnResetDevice();
    if (s_pFontBoldCash)   s_pFontBoldCash->OnResetDevice();
    if (s_pFontBoldHp)     s_pFontBoldHp->OnResetDevice();
    if (s_pFontBoldInfo)   s_pFontBoldInfo->OnResetDevice();
    if (s_pFontBoldMicro)  s_pFontBoldMicro->OnResetDevice();
    for (int i = 0; i < 3; ++i)
    {
        if (s_pFontFps[i]) s_pFontFps[i]->OnResetDevice();
    }
    if (s_pTextSprite) s_pTextSprite->OnResetDevice();
    SettingsMenu::OnResetDevice();
}
static void Setup2DPrimitiveStates(IDirect3DDevice9* dev)
{
    if (!dev) return;
    if (s_textBatchActive) FlushTextBatch();
    if (!s_primitiveStatesDirty) return;
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE,
        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
        D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetTexture(0, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    dev->SetFVF(FVF_HUD2D);
    s_primitiveStatesDirty = false;
    s_texRectStatesDirty = true;
}
static inline void Submit2DPrimitive(IDirect3DDevice9* dev, D3DPRIMITIVETYPE primType, UINT primCount, const void* verts, UINT stride)
{
    if (s_textBatchActive) FlushTextBatch();
    const LARGE_INTEGER t0 = PerfLog::Now();
    Setup2DPrimitiveStates(dev);
    dev->DrawPrimitiveUP(primType, primCount, verts, stride);
    if (PerfLog::s_enabled)
    {
        PerfLog::g_acc.shapeDIPs++;
        PerfLog::AddTicks(PerfLog::g_acc.shapes, t0);
    }
}
void CardHud::DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f) return;
    HudVertex2D vertices[4] = {
        { x,     y,     0.0f, 1.0f, color },
        { x + w, y,     0.0f, 1.0f, color },
        { x,     y + h, 0.0f, 1.0f, color },
        { x + w, y + h, 0.0f, 1.0f, color }
    };
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(HudVertex2D));
}
void CardHud::DrawBorderRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
    DrawFilledRect(pDevice, x, y, w, thickness, color);
    DrawFilledRect(pDevice, x, y + h - thickness, w, thickness, color);
    DrawFilledRect(pDevice, x, y + thickness, thickness, h - (thickness * 2.0f), color);
    DrawFilledRect(pDevice, x + w - thickness, y + thickness, thickness, h - (thickness * 2.0f), color);
}
void CardHud::DrawCircleSolid(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD color, int segments)
{
    if (!pDevice || radius <= 0.0f) return;
    if (segments < 32) segments = 32;
    if (segments > 64) segments = 64;
    const float pi2 = 6.28318530718f;
    const float halfStep = (pi2 / static_cast<float>(segments)) * 0.5f;
    const float aaHalf = (radius >= 3.0f) ? 0.65f : 0.0f;
    const float rCore = (std::max)(0.0f, radius - aaHalf);
    const float rOuter = radius + aaHalf;
    const DWORD zeroAlphaCol = color & 0x00FFFFFFu;

    HudVertex2D vertices[66];
    vertices[0] = { cx, cy, 0.0f, 1.0f, color };
    HudVertex2D fringe[130];

    for (int i = 0; i < segments; ++i)
    {
        const float theta = halfStep + (static_cast<float>(i) / static_cast<float>(segments)) * pi2;
        const float cs = cosf(theta);
        const float sn = sinf(theta);
        vertices[i + 1] = { cx + cs * rCore, cy + sn * rCore, 0.0f, 1.0f, color };
        if (aaHalf > 0.0f)
        {
            fringe[i * 2 + 0] = { cx + cs * rCore,  cy + sn * rCore,  0.0f, 1.0f, color };
            fringe[i * 2 + 1] = { cx + cs * rOuter, cy + sn * rOuter, 0.0f, 1.0f, zeroAlphaCol };
        }
    }
    vertices[segments + 1] = vertices[1];
    if (rCore > 0.1f)
        Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, segments, vertices, sizeof(HudVertex2D));

    if (aaHalf > 0.0f)
    {
        fringe[segments * 2 + 0] = fringe[0];
        fringe[segments * 2 + 1] = fringe[1];
        Submit2DPrimitive(pDevice, D3DPT_TRIANGLESTRIP, segments * 2, fringe, sizeof(HudVertex2D));
    }
}
void CardHud::DrawCircleBorder(IDirect3DDevice9* pDevice, float cx, float cy, float radius, float thickness, DWORD color, int segments)
{
    if (!pDevice || radius <= 0.0f || thickness <= 0.0f) return;
    if (segments < 16) segments = 16;
    if (segments > 48) segments = 48;
    const float rOuter = radius;
    const float rInner = (radius > thickness) ? (radius - thickness) : 0.0f;
    const float pi2 = 6.28318530718f;
    HudVertex2D v[(48 + 1) * 2];
    for (int i = 0; i <= segments; ++i)
    {
        float theta = (static_cast<float>(i % segments) / static_cast<float>(segments)) * pi2;
        float c = cosf(theta);
        float s = sinf(theta);
        v[i * 2 + 0] = { cx + c * rOuter, cy + s * rOuter, 0.0f, 1.0f, color };
        v[i * 2 + 1] = { cx + c * rInner, cy + s * rInner, 0.0f, 1.0f, color };
    }
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLESTRIP, segments * 2, v, sizeof(HudVertex2D));
}
static inline void AppendRectTris(HudVertex2D* out, int& count, float x, float y, float w, float h, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f) return;
    const float x2 = x + w;
    const float y2 = y + h;
    out[count++] = { x,  y,  0.0f, 1.0f, color };
    out[count++] = { x2, y,  0.0f, 1.0f, color };
    out[count++] = { x,  y2, 0.0f, 1.0f, color };
    out[count++] = { x2, y,  0.0f, 1.0f, color };
    out[count++] = { x2, y2, 0.0f, 1.0f, color };
    out[count++] = { x,  y2, 0.0f, 1.0f, color };
}
static inline void GetCornerArcOffset(int cornerQuad, int step, float& outCos, float& outSin)
{
    constexpr int kSegs = 8;
    static bool s_lutInit = false;
    static float s_qCos[kSegs + 1]{};
    static float s_qSin[kSegs + 1]{};
    if (!s_lutInit)
    {
        const float halfPi = 1.5707963268f;
        for (int i = 0; i <= kSegs; ++i)
        {
            const float a = (static_cast<float>(i) / static_cast<float>(kSegs)) * halfPi;
            s_qCos[i] = cosf(a);
            s_qSin[i] = sinf(a);
        }
        s_lutInit = true;
    }
    switch (cornerQuad)
    {
    case 0:  outCos =  s_qCos[step]; outSin =  s_qSin[step]; break; // 0..pi/2
    case 1:  outCos = -s_qSin[step]; outSin =  s_qCos[step]; break; // pi/2..pi
    case 2:  outCos = -s_qCos[step]; outSin = -s_qSin[step]; break; // pi..1.5pi
    default: outCos =  s_qSin[step]; outSin = -s_qCos[step]; break; // 1.5pi..2pi
    }
}
static inline void AppendCornerArcTris(HudVertex2D* out, int& count, float cx, float cy, float radius, int cornerQuad, DWORD color)
{
    if (radius <= 0.0f) return;
    float oc = 0.0f, os = 0.0f;
    GetCornerArcOffset(cornerQuad, 0, oc, os);
    float prevX = cx + oc * radius;
    float prevY = cy + os * radius;
    for (int i = 1; i <= 8; ++i)
    {
        GetCornerArcOffset(cornerQuad, i, oc, os);
        const float curX = cx + oc * radius;
        const float curY = cy + os * radius;
        out[count++] = { cx,    cy,    0.0f, 1.0f, color };
        out[count++] = { prevX, prevY, 0.0f, 1.0f, color };
        out[count++] = { curX,  curY,  0.0f, 1.0f, color };
        prevX = curX;
        prevY = curY;
    }
}
void CardHud::DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, DWORD color)
{
    if (!pDevice || w <= 0.0f || h <= 0.0f) return;
    if (radius <= 0.0f)
    {
        DrawFilledRect(pDevice, x, y, w, h, color);
        return;
    }
    if (radius > w * 0.5f) radius = w * 0.5f;
    if (radius > h * 0.5f) radius = h * 0.5f;
    // Batch mutually-exclusive rectangles + 4 quarter-arcs into 1 stack DrawPrimitiveUP call:
    HudVertex2D verts[120];
    int vertCount = 0;
    AppendRectTris(verts, vertCount, x + radius, y, w - (radius * 2.0f), h, color);
    AppendRectTris(verts, vertCount, x, y + radius, radius, h - (radius * 2.0f), color);
    AppendRectTris(verts, vertCount, x + w - radius, y + radius, radius, h - (radius * 2.0f), color);
    AppendCornerArcTris(verts, vertCount, x + radius,     y + radius,     radius, 2, color);
    AppendCornerArcTris(verts, vertCount, x + w - radius, y + radius,     radius, 3, color);
    AppendCornerArcTris(verts, vertCount, x + w - radius, y + h - radius, radius, 0, color);
    AppendCornerArcTris(verts, vertCount, x + radius,     y + h - radius, radius, 1, color);
    if (vertCount >= 3)
    {
        Submit2DPrimitive(pDevice, D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), verts, sizeof(HudVertex2D));
    }
}
void CardHud::DrawHalfRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float radius, bool roundLeft, bool roundRight, DWORD color)
{
    if (!pDevice || w <= 0.0f || h <= 0.0f) return;
    if (radius <= 0.0f || (!roundLeft && !roundRight))
    {
        DrawFilledRect(pDevice, x, y, w, h, color);
        return;
    }
    if (radius > h * 0.5f) radius = h * 0.5f;
    if (radius > w) radius = w;

    if (roundLeft && roundRight)
    {
        DrawRoundedRect(pDevice, x, y, w, h, radius, color);
        return;
    }

    if (w <= radius)
    {
        DrawFilledRect(pDevice, x, y, w, h, color);
        return;
    }

    HudVertex2D verts[64];
    int vertCount = 0;
    if (roundLeft)
    {
        AppendRectTris(verts, vertCount, x + radius, y, w - radius, h, color);
        if (h > radius * 2.0f)
            AppendRectTris(verts, vertCount, x, y + radius, radius, h - (radius * 2.0f), color);
        AppendCornerArcTris(verts, vertCount, x + radius, y + radius,     radius, 2, color);
        AppendCornerArcTris(verts, vertCount, x + radius, y + h - radius, radius, 1, color);
    }
    else if (roundRight)
    {
        AppendRectTris(verts, vertCount, x, y, w - radius, h, color);
        if (h > radius * 2.0f)
            AppendRectTris(verts, vertCount, x + w - radius, y + radius, radius, h - (radius * 2.0f), color);
        AppendCornerArcTris(verts, vertCount, x + w - radius, y + radius,     radius, 3, color);
        AppendCornerArcTris(verts, vertCount, x + w - radius, y + h - radius, radius, 0, color);
    }
    if (vertCount >= 3)
    {
        Submit2DPrimitive(pDevice, D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), verts, sizeof(HudVertex2D));
    }
}
void CardHud::DrawUnifiedHpArmourBar(IDirect3DDevice9* pDevice, float x, float y, float w, float h,
                                     float hpRatio, float apRatio, DWORD hpColor, DWORD apColor)
{
    if (!pDevice || w <= 0.0f || h <= 0.0f) return;

    hpRatio = std::clamp(hpRatio, 0.0f, 1.0f);
    apRatio = std::clamp(apRatio, 0.0f, 1.0f);

    const float halfW = w * 0.5f;
    const float hpW = halfW * hpRatio;
    const float apW = halfW * apRatio;
    const float rad = h * 0.5f;

    if (hpW > 0.0f && apW > 0.0f)
    {
        // 1. Health (Red): left end rounded, right end flat vertical at (x + hpW)
        DrawHalfRoundedRect(pDevice, x, y, hpW, h, rad, true, false, hpColor);

        // 2. Armour (White): starts seamlessly at (x + hpW) with ZERO gap!
        const bool roundRight = (apRatio >= 0.99f && hpRatio >= 0.99f);
        DrawHalfRoundedRect(pDevice, x + hpW, y, apW, h, rad, false, roundRight, apColor);
    }
    else if (hpW > 0.0f)
    {
        const bool roundRight = (hpRatio >= 0.99f);
        DrawHalfRoundedRect(pDevice, x, y, hpW, h, rad, true, roundRight, hpColor);
    }
    else if (apW > 0.0f)
    {
        const bool roundRight = (apRatio >= 0.99f);
        DrawHalfRoundedRect(pDevice, x, y, apW, h, rad, true, roundRight, apColor);
    }
}
void CardHud::DrawRoundedBorder(IDirect3DDevice9* dev, float x, float y, float w, float h, float radius, float thickness, DWORD color)
{
    if (!dev || w <= 0.0f || h <= 0.0f) return;
    if (radius <= 0.0f)
    {
        DrawBorderRect(dev, x, y, w, h, thickness, color);
        return;
    }
    if (radius > w * 0.5f) radius = w * 0.5f;
    if (radius > h * 0.5f) radius = h * 0.5f;
    constexpr int arcSegs = 8;
    HudVertex2D line[(arcSegs + 1) * 4 + 1];
    int count = 0;
    auto addCorner = [&](float cx, float cy, int cornerQuad) {
        for (int i = 0; i <= arcSegs; ++i)
        {
            float oc = 0.0f, os = 0.0f;
            GetCornerArcOffset(cornerQuad, i, oc, os);
            line[count++] = { cx + oc * radius, cy + os * radius, 0.0f, 1.0f, color };
        }
    };
    addCorner(x + w - radius, y + radius,     3);
    addCorner(x + w - radius, y + h - radius, 0);
    addCorner(x + radius,     y + h - radius, 1);
    addCorner(x + radius,     y + radius,     2);
    line[count++] = line[0];
    Submit2DPrimitive(dev, D3DPT_LINESTRIP, static_cast<UINT>(count - 1), line, sizeof(HudVertex2D));
}
void CardHud::DrawVectorStar(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    const float innerR = radius * 0.42f;
    const float kPi = 3.14159265f;
    HudVertex2D fan[12];
    fan[0] = { cx, cy, 0.0f, 1.0f, fillColor };
    for (int k = 0; k <= 10; ++k)
    {
        float angle = -kPi * 0.5f + (static_cast<float>(k % 10) * (2.0f * kPi / 10.0f));
        float r = (k % 2 == 0) ? radius : innerR;
        fan[k + 1] = { cx + r * cosf(angle), cy + r * sinf(angle), 0.0f, 1.0f, fillColor };
    }
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, 10, fan, sizeof(HudVertex2D));
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D outline[11];
        for (int k = 0; k <= 10; ++k)
        {
            outline[k] = fan[k + 1];
            outline[k].color = outlineColor;
        }
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, 10, outline, sizeof(HudVertex2D));
    }
}
void CardHud::DrawVectorShield(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    float cx = x + w * 0.5f;
    float topY = y;
    float midY = y + h * 0.6f;
    float botY = y + h;
    HudVertex2D fan[7] = {
        { cx,     y + h * 0.5f, 0.0f, 1.0f, fillColor },
        { x,      topY,         0.0f, 1.0f, fillColor },
        { x + w,  topY,         0.0f, 1.0f, fillColor },
        { x + w,  midY,         0.0f, 1.0f, fillColor },
        { cx,     botY,         0.0f, 1.0f, fillColor },
        { x,      midY,         0.0f, 1.0f, fillColor },
        { x,      topY,         0.0f, 1.0f, fillColor }
    };
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, 5, fan, sizeof(HudVertex2D));
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D outline[6] = { fan[1], fan[2], fan[3], fan[4], fan[5], fan[1] };
        for (int i = 0; i < 6; ++i) outline[i].color = outlineColor;
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, 5, outline, sizeof(HudVertex2D));
    }
}
void CardHud::DrawVectorHeart(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    const float kPi = 3.14159265f;
    const int segments = 32;
    HudVertex2D fan[34];
    fan[0] = { cx, cy + radius * 0.15f, 0.0f, 1.0f, fillColor };
    for (int i = 0; i <= segments; ++i)
    {
        float t = static_cast<float>(i) * (2.0f * kPi / static_cast<float>(segments));
        float hx = 16.0f * powf(sinf(t), 3.0f);
        float hy = -(13.0f * cosf(t) - 5.0f * cosf(2.0f * t) - 2.0f * cosf(3.0f * t) - cosf(4.0f * t));
        float scaleH = (radius / 17.0f);
        fan[i + 1] = { cx + hx * scaleH, cy + hy * scaleH, 0.0f, 1.0f, fillColor };
    }
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, segments, fan, sizeof(HudVertex2D));
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D outline[33];
        for (int i = 0; i <= segments; ++i)
        {
            outline[i] = fan[i + 1];
            outline[i].color = outlineColor;
        }
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, segments, outline, sizeof(HudVertex2D));
    }
}
void CardHud::DrawVectorBullet(IDirect3DDevice9* pDevice, float cx, float cy, float w, float h, DWORD color, DWORD outlineColor)
{
    if (!pDevice) return;
    float hw = w * 0.5f;
    float hh = h * 0.5f;
    // Bullet cartridge points (normalized -1..1 in X, -1..1 in Y)
    // Ogive bullet tip, shoulder, case, extractor groove, rim
    const int ptCount = 13;
    float pts[ptCount][2] = {
        { 0.0f,  -1.0f },    // 0: tip
        { 0.65f, -0.45f },   // 1: ogive right
        { 0.85f, -0.20f },   // 2: shoulder right
        { 0.85f,  0.65f },   // 3: case bottom right
        { 0.65f,  0.72f },   // 4: extractor groove right
        { 0.85f,  0.80f },   // 5: rim top right
        { 0.85f,  1.0f  },   // 6: rim bottom right
        { -0.85f, 1.0f  },   // 7: rim bottom left
        { -0.85f, 0.80f },   // 8: rim top left
        { -0.65f, 0.72f },   // 9: extractor groove left
        { -0.85f, 0.65f },   // 10: case bottom left
        { -0.85f, -0.20f },  // 11: shoulder left
        { -0.65f, -0.45f }   // 12: ogive left
    };
    HudVertex2D fan[ptCount + 2];
    fan[0] = { cx, cy + hh * 0.1f, 0.0f, 1.0f, color };
    for (int i = 0; i < ptCount; ++i)
    {
        fan[i + 1] = { cx + pts[i][0] * hw, cy + pts[i][1] * hh, 0.0f, 1.0f, color };
    }
    fan[ptCount + 1] = fan[1];
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, ptCount, fan, sizeof(HudVertex2D));
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D outline[ptCount + 1];
        for (int i = 0; i < ptCount; ++i)
        {
            outline[i] = fan[i + 1];
            outline[i].color = outlineColor;
        }
        outline[ptCount] = outline[0];
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, ptCount, outline, sizeof(HudVertex2D));
    }
}
void CardHud::DrawVectorLightning(IDirect3DDevice9* pDevice, float cx, float cy, float w, float h, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    float hw = w * 0.5f;
    float hh = h * 0.5f;
    HudVertex2D fan[8] = {
        { cx, cy, 0.0f, 1.0f, fillColor },
        { cx + hw * 0.2f,  cy - hh,        0.0f, 1.0f, fillColor },
        { cx - hw * 0.8f,  cy + hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx - hw * 0.1f,  cy + hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx - hw * 0.3f,  cy + hh,        0.0f, 1.0f, fillColor },
        { cx + hw * 0.8f,  cy - hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx + hw * 0.1f,  cy - hh * 0.1f, 0.0f, 1.0f, fillColor },
        { cx + hw * 0.2f,  cy - hh,        0.0f, 1.0f, fillColor }
    };
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, 6, fan, sizeof(HudVertex2D));
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D outline[7];
        for (int i = 0; i < 7; ++i) { outline[i] = fan[i + 1]; outline[i].color = outlineColor; }
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, 6, outline, sizeof(HudVertex2D));
    }
}
void CardHud::DrawVectorEye(IDirect3DDevice9* pDevice, float cx, float cy, float sz, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    float hw = sz * 0.52f;
    float hh = sz * 0.28f;
    const int segs = 8;
    HudVertex2D fan[segs * 2 + 2];
    fan[0] = { cx, cy, 0.0f, 1.0f, fillColor };
    // Upper curve (-hw to +hw)
    for (int i = 0; i <= segs; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float x = -hw + 2.0f * hw * t;
        float normX = x / hw;
        float y = -hh * (1.0f - normX * normX);
        fan[i + 1] = { cx + x, cy + y, 0.0f, 1.0f, fillColor };
    }
    // Lower curve (+hw to -hw)
    for (int i = 0; i <= segs; ++i)
    {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float x = hw - 2.0f * hw * t;
        float normX = x / hw;
        float y = hh * (1.0f - normX * normX);
        fan[segs + 1 + i + 1] = { cx + x, cy + y, 0.0f, 1.0f, fillColor };
    }
    Submit2DPrimitive(pDevice, D3DPT_TRIANGLEFAN, segs * 2, fan, sizeof(HudVertex2D));
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D outline[segs * 2 + 1];
        for (int i = 0; i <= segs * 2; ++i)
        {
            outline[i] = fan[i + 1];
            outline[i].color = outlineColor;
        }
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, segs * 2, outline, sizeof(HudVertex2D));
    }
    // Center Pupil / Iris
    float pupilR = sz * 0.16f;
    DrawCircleSolid(pDevice, cx, cy, pupilR, outlineColor ? outlineColor : D3DCOLOR_ARGB(255, 18, 18, 22), 16);
    DrawCircleSolid(pDevice, cx, cy, pupilR * 0.5f, fillColor, 12);
}
void CardHud::DrawVectorOxygen(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice) return;
    const float lobeW = radius * 0.72f;
    const float lobeH = radius * 1.25f;
    const float lobeGap = radius * 0.18f;
    // Left lobe
    DrawPill(pDevice, cx - lobeGap - lobeW, cy - lobeH * 0.35f, lobeW, lobeH, fillColor, outlineColor);
    // Right lobe
    DrawPill(pDevice, cx + lobeGap, cy - lobeH * 0.35f, lobeW, lobeH, fillColor, outlineColor);
    // Trachea stem
    const float stemW = radius * 0.28f;
    const float stemH = radius * 0.55f;
    DrawPill(pDevice, cx - stemW * 0.5f, cy - lobeH * 0.35f - stemH * 0.6f, stemW, stemH, fillColor, outlineColor);
}
static bool IsPlayerPedSubmerged(CPlayerPed* pPed)
{
    if (!pPed) return false;
    if (pPed->bSubmergedInWater || pPed->bIsDrowning) return true;
    if (pPed->m_pVehicle && pPed->m_pVehicle->bSubmergedInWater) return true;
    if (pPed->m_pIntelligence)
    {
        CTaskSimpleSwim* pSwim = pPed->m_pIntelligence->GetTaskSwim();
        if (pSwim && pSwim->m_nSwimState >= 3) return true; // SWIM_DIVE_UNDERWATER, SWIM_UNDERWATER_SPRINTING, SWIM_BACK_TO_SURFACE
    }
    return false;
}
static float GetPlayerMaxBreath()
{
    float maxBreath = CStats::GetFatAndMuscleModifier(static_cast<eStatModAbilities>(8));
    return (maxBreath > 0.0f) ? maxBreath : 1670.0f;
}
void CardHud::DrawPill(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD fillColor, DWORD outlineColor)
{
    if (!pDevice || w <= 0.0f || h <= 0.0f) return;
    float r = h * 0.5f;
    if (r > w * 0.5f) r = w * 0.5f;
    constexpr int arcSegs = 8;
    // Fill (batched center rect + 4 quarter-circle fans into 1 stack DrawPrimitiveUP)
    if ((fillColor & 0xFF000000) != 0)
    {
        HudVertex2D verts[120];
        int vertCount = 0;
        if (w > 2.0f * r)
            AppendRectTris(verts, vertCount, x + r, y, w - 2.0f * r, h, fillColor);
        const float cy = y + h * 0.5f;
        AppendCornerArcTris(verts, vertCount, x + r,     cy, r, 1, fillColor);
        AppendCornerArcTris(verts, vertCount, x + r,     cy, r, 2, fillColor);
        AppendCornerArcTris(verts, vertCount, x + w - r, cy, r, 3, fillColor);
        AppendCornerArcTris(verts, vertCount, x + w - r, cy, r, 0, fillColor);
        if (vertCount >= 3)
        {
            Submit2DPrimitive(pDevice, D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), verts, sizeof(HudVertex2D));
        }
    }
    // Outline
    if ((outlineColor & 0xFF000000) != 0)
    {
        HudVertex2D line[(arcSegs + 1) * 4 + 1];
        int count = 0;
        const float leftCx = x + r;
        const float rightCx = x + w - r;
        const float cy = y + h * 0.5f;
        auto appendHalfArc = [&](float cx, int cornerQuad) {
            for (int i = 0; i <= arcSegs; ++i)
            {
                float oc = 0.0f, os = 0.0f;
                GetCornerArcOffset(cornerQuad, i, oc, os);
                line[count++] = { cx + oc * r, cy + os * r, 0.0f, 1.0f, outlineColor };
            }
        };
        appendHalfArc(rightCx, 3);
        appendHalfArc(rightCx, 0);
        appendHalfArc(leftCx,  1);
        appendHalfArc(leftCx,  2);
        line[count++] = line[0];
        Submit2DPrimitive(pDevice, D3DPT_LINESTRIP, static_cast<UINT>(count - 1), line, sizeof(HudVertex2D));
    }
}
std::string CardHud::FormatMoneyCommas(int money)
{
    char buf[32];
    sprintf_s(buf, "%d", std::abs(money));
    std::string s(buf);
    int insertPos = static_cast<int>(s.length()) - 3;
    while (insertPos > 0)
    {
        s.insert(insertPos, ",");
        insertPos -= 3;
    }
    if (money < 0) s = "-" + s;
    return "$" + s;
}
std::string CardHud::FormatMoneySpaces(int money)
{
    bool neg = money < 0;
    int64_t v = neg ? -static_cast<int64_t>(money) : money;
    std::string s = std::to_string(v);
    int len = static_cast<int>(s.length());
    int firstGroup = len % 3;
    if (firstGroup == 0) firstGroup = 3;
    std::string res;
    if (neg) res += "-";
    res += s.substr(0, firstGroup);
    for (int i = firstGroup; i < len; i += 3)
    {
        res += " ";
        res += s.substr(i, 3);
    }
    return res;
}
std::string CardHud::FormatMoneyDots(int money)
{
    bool neg = money < 0;
    int64_t v = neg ? -static_cast<int64_t>(money) : money;
    std::string s = std::to_string(v);
    int len = static_cast<int>(s.length());
    int firstGroup = len % 3;
    if (firstGroup == 0) firstGroup = 3;
    std::string res;
    if (neg) res += "-";
    res += s.substr(0, firstGroup);
    for (int i = firstGroup; i < len; i += 3)
    {
        res += ".";
        res += s.substr(i, 3);
    }
    return res;
}
int CardHud::GetPlayerWantedLevelSafe(CPlayerPed* pPed)
{
    int wanted = 0;
    // Source 1: SA-MP Canonical Wanted Level Address (0x0058DB60)
    // In SA-MP, when the server sets wanted level via RPC 133 (SetPlayerWantedLevel),
    // SA-MP's CGame::SetWantedLevel directly writes the level byte to 0x0058DB60.
    if (SampUtils::IsSampAvailable())
    {
        __try
        {
            BYTE sampWanted = *reinterpret_cast<const BYTE*>(0x0058DB60);
            if (sampWanted <= 6)
            {
                wanted = static_cast<int>(sampWanted);
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }
    // Source 2: FindPlayerWanted(-1) - Native CWanted
    if (wanted == 0)
    {
        CWanted* pWanted = FindPlayerWanted(-1);
        if (pWanted)
        {
            wanted = static_cast<int>(pWanted->m_nWantedLevel);
            if (wanted == 0 && pWanted->m_nWantedLevelBeforeParole > 0)
            {
                wanted = static_cast<int>(pWanted->m_nWantedLevelBeforeParole);
            }
            if (wanted == 0 && pWanted->m_nChaosLevel > 0)
            {
                unsigned int chaos = pWanted->m_nChaosLevel;
                if (chaos >= 4800) wanted = 6;
                else if (chaos >= 2400) wanted = 5;
                else if (chaos >= 1200) wanted = 4;
                else if (chaos >= 550)  wanted = 3;
                else if (chaos >= 180)  wanted = 2;
                else if (chaos >= 50)   wanted = 1;
            }
        }
    }
    // Source 3: Player's CWanted via CPlayerPed -> m_pPlayerData -> m_pWanted
    if (wanted == 0 && pPed && pPed->m_pPlayerData && pPed->m_pPlayerData->m_pWanted)
    {
        wanted = static_cast<int>(pPed->m_pPlayerData->m_pWanted->m_nWantedLevel);
        if (wanted == 0 && pPed->m_pPlayerData->m_pWanted->m_nWantedLevelBeforeParole > 0)
        {
            wanted = static_cast<int>(pPed->m_pPlayerData->m_pWanted->m_nWantedLevelBeforeParole);
        }
        if (wanted == 0 && pPed->m_pPlayerData->m_pWanted->m_nChaosLevel > 0)
        {
            unsigned int chaos = pPed->m_pPlayerData->m_pWanted->m_nChaosLevel;
            if (chaos >= 4800) wanted = 6;
            else if (chaos >= 2400) wanted = 5;
            else if (chaos >= 1200) wanted = 4;
            else if (chaos >= 550)  wanted = 3;
            else if (chaos >= 180)  wanted = 2;
            else if (chaos >= 50)   wanted = 1;
        }
    }
    // Source 4: CPlayerPed::GetWantedLevel()
    if (wanted == 0 && pPed)
    {
        __try
        {
            wanted = pPed->GetWantedLevel();
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }
    // Source 5: CWorld::Players[0]
    if (wanted == 0 && CWorld::Players[0].m_pPed && CWorld::Players[0].m_pPed->m_pPlayerData && CWorld::Players[0].m_pPed->m_pPlayerData->m_pWanted)
    {
        wanted = static_cast<int>(CWorld::Players[0].m_pPed->m_pPlayerData->m_pWanted->m_nWantedLevel);
    }
    // Source 6: CHud::m_LastWanted (0xBAA420)
    if (wanted == 0)
    {
        int lastWanted = *reinterpret_cast<int*>(0xBAA420);
        if (lastWanted > 0 && lastWanted <= 6)
            wanted = lastWanted;
    }
    if (wanted < 0) wanted = 0;
    if (wanted > 6) wanted = 6;
    static int s_lastLoggedWanted = -1;
    if (wanted != s_lastLoggedWanted)
    {
        BYTE raw58 = 0;
        __try { raw58 = *reinterpret_cast<const BYTE*>(0x0058DB60); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        Log("[CardHUD] Wanted level detected: %d (0x58DB60: %d)\n", wanted, static_cast<int>(raw58));
        s_lastLoggedWanted = wanted;
    }
    return wanted;
}
void CardHud::DrawTexturedRect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTexture, float x, float y, float w, float h, DWORD color)
{
    if (!pDevice || !pTexture) return;
    if (s_textBatchActive) FlushTextBatch();
    const LARGE_INTEGER t0 = PerfLog::Now();
    struct VertexTex
    {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    VertexTex verts[4] = {
        { x,     y,     0.0f, 1.0f, color, 0.0f, 0.0f },
        { x + w, y,     0.0f, 1.0f, color, 1.0f, 0.0f },
        { x,     y + h, 0.0f, 1.0f, color, 0.0f, 1.0f },
        { x + w, y + h, 0.0f, 1.0f, color, 1.0f, 1.0f }
    };
    if (s_texRectStatesDirty)
    {
        EnsureTexRectStates(pDevice);
    }
    pDevice->SetTexture(0, pTexture);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(VertexTex));
    s_primitiveStatesDirty = true;  // FVF and texture stage changed
    if (PerfLog::s_enabled)
    {
        PerfLog::g_acc.texDIPs++;
        PerfLog::AddTicks(PerfLog::g_acc.texRects, t0);
    }
}
static DWORD s_sheenStartTick = 0;
static DWORD s_nextSheenTick = 0;
void CardHud::TriggerRpgSheen()
{
    DWORD now = GetTickCount();
    s_sheenStartTick = now;
    // Schedule next sheen randomly between 6s (6000ms) and 30s (30000ms) after this sweep completes
    DWORD delay = 6000 + (static_cast<DWORD>(rand()) % 24001);
    s_nextSheenTick = now + 950 + delay;
}
static DWORD s_borderSweepStartTick = 0;
static DWORD s_nextBorderSweepTick = 0;
void CardHud::TriggerRpgBorderSweep()
{
    DWORD now = GetTickCount();
    s_borderSweepStartTick = now;
    DWORD delay = 6000 + (static_cast<DWORD>(rand()) % 24001);
    s_nextBorderSweepTick = now + 1050 + delay;
}
void CardHud::DrawBorderLightEffect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pBorderTexture, float x, float y, float w, float h, float scale, int overrideMode)
{
    if (!pDevice || !pBorderTexture || w <= 0.0f || h <= 0.0f) return;
    const int mode = (overrideMode >= 0) ? overrideMode : Config::GetRpgBorderLightMode();
    if (mode <= 0) return; // Mode 0 = Off
    const DWORD curTick = GetTickCount();
    // Mode-specific timing logic
    if (mode == 2) // Periodic Sweep (6s - 30s)
    {
        if (s_nextBorderSweepTick == 0)
        {
            s_nextBorderSweepTick = curTick + 4000 + (static_cast<DWORD>(rand()) % 6001);
        }
        if (curTick >= s_nextBorderSweepTick)
        {
            s_borderSweepStartTick = curTick;
            DWORD randomDelay = SettingsMenu::IsOpen() ? 1500 : (6000 + (static_cast<DWORD>(rand()) % 24001));
            s_nextBorderSweepTick = curTick + 1050 + randomDelay;
        }
        if (s_borderSweepStartTick == 0 || curTick < s_borderSweepStartTick) return;
        DWORD elapsed = curTick - s_borderSweepStartTick;
        if (elapsed > 1050) return; // Idle rest phase
    }
    const LARGE_INTEGER t0 = PerfLog::Now();
    constexpr int GRID_STEPS = 16;
    static float s_angFromTop[GRID_STEPS + 1][GRID_STEPS + 1];
    static bool s_lutInit = false;
    if (!s_lutInit)
    {
        for (int j = 0; j <= GRID_STEPS; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(GRID_STEPS);
            for (int i = 0; i <= GRID_STEPS; ++i)
            {
                const float u = static_cast<float>(i) / static_cast<float>(GRID_STEPS);
                const float ang = atan2f(v - 0.5f, u - 0.5f);
                s_angFromTop[j][i] = fmodf(ang - (-1.5707963f) + 6.2831853f, 6.2831853f);
            }
        }
        s_lutInit = true;
    }

    // Hoist frame-constant animation phase values outside the grid loop
    const float kTwoPi = 6.2831853f;
    float mode1HeadAng = 0.0f;
    float mode2T = 0.0f, mode2FillMax = 0.0f, mode2FadeVal = 0.0f;
    float mode3T = 0.0f, mode3HeadAng = 0.0f, mode3FillMax = 0.0f, mode3PulseVal = 0.0f;
    if (mode == 1)
    {
        mode1HeadAng = (fmodf(static_cast<float>(curTick), 1400.0f) / 1400.0f) * kTwoPi;
    }
    else if (mode == 2)
    {
        DWORD elapsed = curTick - s_borderSweepStartTick;
        mode2T = static_cast<float>(elapsed) / 1050.0f;
        mode2FillMax = (mode2T / 0.72f) * kTwoPi;
        if (mode2T > 0.72f)
            mode2FadeVal = 0.6f * cosf(((mode2T - 0.72f) / 0.28f) * 1.5707963f);
    }
    else if (mode == 3)
    {
        mode3T = fmodf(static_cast<float>(curTick), 2800.0f) / 2800.0f;
        if (mode3T <= 0.50f)
            mode3HeadAng = (mode3T / 0.50f) * kTwoPi;
        else if (mode3T <= 0.80f)
            mode3FillMax = ((mode3T - 0.50f) / 0.30f) * kTwoPi;
        else
            mode3PulseVal = 0.7f * cosf(((mode3T - 0.80f) / 0.20f) * 1.5707963f);
    }

    auto CalcColorFromAngle = [&](float angFromTop) -> DWORD {
        float intensity = 0.0f;
        if (mode == 1)
        {
            float dAng = angFromTop - mode1HeadAng;
            if (dAng < 0.0f) dAng += kTwoPi;
            constexpr float tailLen = 1.30f;
            constexpr float leadLen = 0.25f;
            if (dAng >= (kTwoPi - tailLen))
            {
                float norm = (dAng - (kTwoPi - tailLen)) / tailLen;
                intensity = norm * norm;
            }
            else if (dAng <= leadLen)
            {
                float norm = 1.0f - (dAng / leadLen);
                intensity = norm * norm;
            }
        }
        else if (mode == 2)
        {
            if (mode2T <= 0.72f)
            {
                if (angFromTop <= mode2FillMax)
                {
                    float dist = mode2FillMax - angFromTop;
                    intensity = (dist < 0.6f) ? (1.0f - (dist / 0.6f) * 0.4f) : 0.6f;
                }
            }
            else
            {
                intensity = mode2FadeVal;
            }
        }
        else if (mode == 3)
        {
            if (mode3T <= 0.50f)
            {
                float dAng = angFromTop - mode3HeadAng;
                if (dAng < 0.0f) dAng += kTwoPi;
                constexpr float tailLen = 1.20f;
                constexpr float leadLen = 0.25f;
                if (dAng >= (kTwoPi - tailLen))
                {
                    float norm = (dAng - (kTwoPi - tailLen)) / tailLen;
                    intensity = norm * norm;
                }
                else if (dAng <= leadLen)
                {
                    float norm = 1.0f - (dAng / leadLen);
                    intensity = norm * norm;
                }
            }
            else if (mode3T <= 0.80f)
            {
                if (angFromTop <= mode3FillMax)
                {
                    float dist = mode3FillMax - angFromTop;
                    intensity = (dist < 0.5f) ? (1.0f - (dist / 0.5f) * 0.3f) : 0.7f;
                }
            }
            else
            {
                intensity = mode3PulseVal;
            }
        }
        if (intensity <= 0.005f) return 0;
        float alpha = (intensity >= 1.0f) ? 255.0f : (intensity * 255.0f);
        BYTE a = static_cast<BYTE>(alpha);
        return D3DCOLOR_ARGB(a, 255, 255, 255);
    };

    struct VertexTex
    {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    DWORD gridCol[GRID_STEPS + 1][GRID_STEPS + 1];
    float gridX[GRID_STEPS + 1];
    float gridY[GRID_STEPS + 1];
    float gridUV[GRID_STEPS + 1];
    const float dx = w / static_cast<float>(GRID_STEPS);
    const float dy = h / static_cast<float>(GRID_STEPS);
    for (int k = 0; k <= GRID_STEPS; ++k)
    {
        gridX[k] = x + static_cast<float>(k) * dx;
        gridY[k] = y + static_cast<float>(k) * dy;
        gridUV[k] = static_cast<float>(k) / static_cast<float>(GRID_STEPS);
    }
    for (int j = 0; j <= GRID_STEPS; ++j)
    {
        for (int i = 0; i <= GRID_STEPS; ++i)
        {
            gridCol[j][i] = CalcColorFromAngle(s_angFromTop[j][i]);
        }
    }

    static VertexTex s_lightTris[GRID_STEPS * GRID_STEPS * 6];
    int vertCount = 0;
    for (int j = 0; j < GRID_STEPS; ++j)
    {
        const float y0 = gridY[j];
        const float y1 = gridY[j + 1];
        const float v0 = gridUV[j];
        const float v1 = gridUV[j + 1];
        for (int i = 0; i < GRID_STEPS; ++i)
        {
            const DWORD c00 = gridCol[j][i];
            const DWORD c10 = gridCol[j][i + 1];
            const DWORD c01 = gridCol[j + 1][i];
            const DWORD c11 = gridCol[j + 1][i + 1];
            if (((c00 | c10 | c01 | c11) & 0xFF000000u) == 0)
                continue;

            const float x0 = gridX[i];
            const float x1 = gridX[i + 1];
            const float u0 = gridUV[i];
            const float u1 = gridUV[i + 1];
            s_lightTris[vertCount++] = { x0, y0, 0.0f, 1.0f, c00, u0, v0 };
            s_lightTris[vertCount++] = { x1, y0, 0.0f, 1.0f, c10, u1, v0 };
            s_lightTris[vertCount++] = { x0, y1, 0.0f, 1.0f, c01, u0, v1 };
            s_lightTris[vertCount++] = { x1, y0, 0.0f, 1.0f, c10, u1, v0 };
            s_lightTris[vertCount++] = { x1, y1, 0.0f, 1.0f, c11, u1, v1 };
            s_lightTris[vertCount++] = { x0, y1, 0.0f, 1.0f, c01, u0, v1 };
        }
    }
    if (vertCount < 3)
    {
        PerfLog::AddTicks(PerfLog::g_acc.borderLight, t0);
        return;
    }

    if (s_textBatchActive) FlushTextBatch();
    pDevice->SetTexture(0, pBorderTexture);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE); // Additive luminous gleam!
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);
    pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), s_lightTris, sizeof(VertexTex));
    // Restore standard alpha blending
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetTexture(0, nullptr);
    s_primitiveStatesDirty = true;
    s_texRectStatesDirty = true;
    if (PerfLog::s_enabled)
    {
        PerfLog::g_acc.borderQuads += static_cast<uint64_t>(vertCount / 6);
        PerfLog::AddTicks(PerfLog::g_acc.borderLight, t0);
    }
}
void CardHud::DrawSheenEffect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTexture, float x, float y, float w, float h, float scale)
{
    if (!pDevice || !pTexture || w <= 0.0f || h <= 0.0f) return;
    if (!Config::ShowRpgSheen()) return;
    const DWORD curTick = GetTickCount();
    constexpr DWORD sweepDuration = 950; // 0.95s smooth gliding beam
    // Initialize timer on first run (first sheen 5 to 12 sec after launch)
    if (s_nextSheenTick == 0)
    {
        s_nextSheenTick = curTick + 5000 + (static_cast<DWORD>(rand()) % 7001);
    }
    // Check if it's time for the next periodic random sheen (6s - 30s)
    if (curTick >= s_nextSheenTick)
    {
        s_sheenStartTick = curTick;
        DWORD randomDelay = SettingsMenu::IsOpen() ? 2000 : (6000 + (static_cast<DWORD>(rand()) % 24001));
        s_nextSheenTick = curTick + sweepDuration + randomDelay;
    }
    // Check if a sweep is currently active
    if (s_sheenStartTick == 0 || curTick < s_sheenStartTick) return;
    DWORD elapsed = curTick - s_sheenStartTick;
    if (elapsed > sweepDuration) return; // In idle rest phase
    const float t = static_cast<float>(elapsed) / static_cast<float>(sweepDuration);
    // Diagonal projection: beam travels along ~38 degree diagonal from top-left to bottom-right
    constexpr float cosA = 0.788f;
    constexpr float sinA = 0.615f;
    const float totalProj = w * cosA + h * sinA;
    // Beam travel from -25px * scale to totalProj + 25px * scale
    const float pad = 25.0f * scale;
    const float centerP = -pad + t * (totalProj + pad * 2.0f);
    // Primary beam width and secondary trailing beam
    const float mainWidth = 14.0f * scale;
    const float trailWidth = 6.0f * scale;
    const float trailOffset = 16.0f * scale;
    // Subdivide the mascot bounding box into a 16x16 grid and batch all lit quads into 1 DIP
    constexpr int GRID_STEPS = 16;
    const float dx = w / static_cast<float>(GRID_STEPS);
    const float dy = h / static_cast<float>(GRID_STEPS);
    struct VertexTex
    {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    auto CalcColor = [&](float localX, float localY) -> DWORD {
        float p = localX * cosA + localY * sinA;
        float d1 = fabsf(p - centerP);
        float d2 = fabsf(p - (centerP - trailOffset));
        float alpha = 0.0f;
        if (d1 < mainWidth)
        {
            float norm = d1 / mainWidth;
            float cosVal = cosf(norm * 1.5707963f);
            alpha += 185.0f * (cosVal * cosVal);
        }
        if (d2 < trailWidth)
        {
            float norm = d2 / trailWidth;
            float cosVal = cosf(norm * 1.5707963f);
            alpha += 105.0f * (cosVal * cosVal);
        }
        if (alpha <= 1.0f) return 0;
        BYTE a = static_cast<BYTE>(std::clamp(alpha, 0.0f, 255.0f));
        return D3DCOLOR_ARGB(a, 238, 240, 255);
    };
    DWORD gridColors[GRID_STEPS + 1][GRID_STEPS + 1];
    for (int j = 0; j <= GRID_STEPS; ++j)
    {
        const float ly = static_cast<float>(j) * dy;
        for (int i = 0; i <= GRID_STEPS; ++i)
        {
            gridColors[j][i] = CalcColor(static_cast<float>(i) * dx, ly);
        }
    }
    VertexTex tris[GRID_STEPS * GRID_STEPS * 6];
    int vertCount = 0;
    for (int j = 0; j < GRID_STEPS; ++j)
    {
        const float y0 = y + static_cast<float>(j) * dy;
        const float y1 = y + static_cast<float>(j + 1) * dy;
        const float v0 = static_cast<float>(j) / static_cast<float>(GRID_STEPS);
        const float v1 = static_cast<float>(j + 1) / static_cast<float>(GRID_STEPS);
        for (int i = 0; i < GRID_STEPS; ++i)
        {
            const DWORD c00 = gridColors[j][i];
            const DWORD c10 = gridColors[j][i + 1];
            const DWORD c01 = gridColors[j + 1][i];
            const DWORD c11 = gridColors[j + 1][i + 1];
            if (((c00 | c10 | c01 | c11) >> 24) == 0)
                continue;
            const float x0 = x + static_cast<float>(i) * dx;
            const float x1 = x + static_cast<float>(i + 1) * dx;
            const float u0 = static_cast<float>(i) / static_cast<float>(GRID_STEPS);
            const float u1 = static_cast<float>(i + 1) / static_cast<float>(GRID_STEPS);
            tris[vertCount++] = { x0, y0, 0.0f, 1.0f, c00, u0, v0 };
            tris[vertCount++] = { x1, y0, 0.0f, 1.0f, c10, u1, v0 };
            tris[vertCount++] = { x0, y1, 0.0f, 1.0f, c01, u0, v1 };
            tris[vertCount++] = { x1, y0, 0.0f, 1.0f, c10, u1, v0 };
            tris[vertCount++] = { x1, y1, 0.0f, 1.0f, c11, u1, v1 };
            tris[vertCount++] = { x0, y1, 0.0f, 1.0f, c01, u0, v1 };
        }
    }
    if (vertCount == 0)
        return;
    if (s_textBatchActive) FlushTextBatch();
    const LARGE_INTEGER t0 = PerfLog::Now();
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE); // Additive gleam!
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetPixelShader(nullptr);
    pDevice->SetTexture(0, pTexture);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertCount / 3), tris, sizeof(VertexTex));
    // Restore standard alpha blending
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetTexture(0, nullptr);
    s_primitiveStatesDirty = true;
    s_texRectStatesDirty = true;
    PerfLog::AddTicks(PerfLog::g_acc.sheen, t0);
}
static void EmitTextPasses(ID3DXFont* pFont, ID3DXSprite* spr, int kind, const char* text,
                           float x, float y, float w, float h, DWORD color, DWORD outlineColor, DWORD drawFormat, float outlineDist)
{
    if (kind == 0)
    {
        const float d = (outlineDist > 0.0f) ? outlineDist : 1.5f;
        const float offsets[8][2] = {
            { -d, 0 }, { d, 0 }, { 0, -d }, { 0, d },
            { -d, -d }, { d, -d }, { -d, d }, { d, d }
        };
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
    }
    else if (kind == 1)
    {
        RECT rShadow = {
            static_cast<LONG>(floor(x + 1.5f)),
            static_cast<LONG>(floor(y + 1.5f)),
            static_cast<LONG>(ceil(x + w + 1.5f)),
            static_cast<LONG>(ceil(y + h + 1.5f))
        };
        pFont->DrawTextA(spr, text, -1, &rShadow, drawFormat, D3DCOLOR_ARGB(220, 0, 0, 0));
    }
    else if (kind == 2)
    {
        const float offsets[9][2] = {
            { -1.0f,  0.0f },
            {  1.0f,  0.0f },
            {  0.0f, -1.0f },
            {  0.0f,  1.0f },
            { -1.0f, -1.0f },
            {  1.0f, -1.0f },
            { -1.0f,  1.0f },
            {  1.0f,  1.0f },
            {  0.0f,  1.5f }
        };
        for (int i = 0; i < 9; ++i)
        {
            RECT rOut = {
                static_cast<LONG>(floor(x + offsets[i][0])),
                static_cast<LONG>(floor(y + offsets[i][1])),
                static_cast<LONG>(ceil(x + w + offsets[i][0])),
                static_cast<LONG>(ceil(y + h + offsets[i][1]))
            };
            pFont->DrawTextA(spr, text, -1, &rOut, drawFormat, outlineColor);
        }
    }
    else if (kind == 3)
    {
        const BYTE baseA = static_cast<BYTE>((outlineColor >> 24) & 0xFFu);
        if (baseA > 0)
        {
            const float taps[6][3] = {
                {  0.0f, 1.5f, 0.34f },
                { -1.2f, 1.2f, 0.16f },
                {  1.2f, 1.2f, 0.16f },
                {  0.0f, 2.5f, 0.16f },
                { -2.2f, 1.5f, 0.07f },
                {  2.2f, 1.5f, 0.07f }
            };
            for (int i = 0; i < 6; ++i)
            {
                const BYTE a = static_cast<BYTE>(static_cast<float>(baseA) * taps[i][2]);
                if (a == 0) continue;
                RECT rSh = {
                    static_cast<LONG>(floor(x + taps[i][0])),
                    static_cast<LONG>(floor(y + taps[i][1])),
                    static_cast<LONG>(ceil(x + w + taps[i][0])),
                    static_cast<LONG>(ceil(y + h + taps[i][1]))
                };
                pFont->DrawTextA(spr, text, -1, &rSh, drawFormat, D3DCOLOR_ARGB(a, 0, 0, 0));
            }
        }
    }
    RECT r = {
        static_cast<LONG>(floor(x)),
        static_cast<LONG>(floor(y)),
        static_cast<LONG>(ceil(x + w)),
        static_cast<LONG>(ceil(y + h))
    };
    pFont->DrawTextA(spr, text, -1, &r, drawFormat, color);
}

static void QueueCachedTextSlot(const TextDrawCacheSlot& slot)
{
    if (!s_activeRenderDevice || slot.spans.empty() || slot.verts.empty())
        return;

    for (const TextTexSpan& sp : slot.spans)
    {
        if (!sp.tex || sp.vertCount == 0)
            continue;

        int bucketIdx = -1;
        for (int i = 0; i < s_textTexBucketCount; ++i)
        {
            if (s_textTexBuckets[i].tex == sp.tex)
            {
                bucketIdx = i;
                break;
            }
        }
        if (bucketIdx < 0)
        {
            if (s_textTexBucketCount >= MAX_TEXT_TEX_BUCKETS)
                FlushTextBatch();
            bucketIdx = s_textTexBucketCount++;
            s_textTexBuckets[bucketIdx].tex = sp.tex;
        }
        std::vector<HudTexVert>& dst = s_textTexBuckets[bucketIdx].verts;
        dst.insert(dst.end(),
                   slot.verts.begin() + sp.offset,
                   slot.verts.begin() + sp.offset + sp.vertCount);
    }
    if (s_textTexBucketCount > 0)
        s_textBatchActive = true;
}

static bool BuildSlotSpansFromGlyphs(TextDrawCacheSlot& slot, const std::vector<RecordedGlyph>& glyphs)
{
    slot.spans.clear();
    slot.verts.clear();
    if (glyphs.empty())
        return true;

    IDirect3DTexture9* spanTextures[MAX_TEXT_TEX_BUCKETS];
    std::vector<HudTexVert> spanVerts[MAX_TEXT_TEX_BUCKETS];
    int spanCount = 0;

    for (const RecordedGlyph& g : glyphs)
    {
        if (!g.texture)
            continue;

        UINT texW = 0, texH = 0;
        D3DFORMAT fmt = D3DFMT_UNKNOWN;
        if (!GetTextureInfoCached(g.texture, texW, texH, &fmt) || fmt == D3DFMT_A8)
            return false;

        int sIdx = -1;
        for (int i = 0; i < spanCount; ++i)
        {
            if (spanTextures[i] == g.texture)
            {
                sIdx = i;
                break;
            }
        }
        if (sIdx < 0)
        {
            if (spanCount >= MAX_TEXT_TEX_BUCKETS)
                return false;
            sIdx = spanCount++;
            spanTextures[sIdx] = g.texture;
        }

        const RECT rc = g.hasSrcRect ? g.srcRect : RECT{ 0, 0, static_cast<LONG>(texW), static_cast<LONG>(texH) };
        const float gw = static_cast<float>(rc.right - rc.left);
        const float gh = static_cast<float>(rc.bottom - rc.top);
        if (gw <= 0.0f || gh <= 0.0f)
            continue;

        const float px = (g.hasPos ? g.pos.x : 0.0f) - (g.hasCenter ? g.center.x : 0.0f) - 0.5f;
        const float py = (g.hasPos ? g.pos.y : 0.0f) - (g.hasCenter ? g.center.y : 0.0f) - 0.5f;
        const float invW = 1.0f / static_cast<float>(texW);
        const float invH = 1.0f / static_cast<float>(texH);
        const float u0 = static_cast<float>(rc.left) * invW;
        const float v0 = static_cast<float>(rc.top) * invH;
        const float u1 = static_cast<float>(rc.right) * invW;
        const float v1 = static_cast<float>(rc.bottom) * invH;

        std::vector<HudTexVert>& v = spanVerts[sIdx];
        v.push_back({ px,      py,      0.0f, 1.0f, g.color, u0, v0 });
        v.push_back({ px + gw, py,      0.0f, 1.0f, g.color, u1, v0 });
        v.push_back({ px,      py + gh, 0.0f, 1.0f, g.color, u0, v1 });
        v.push_back({ px + gw, py,      0.0f, 1.0f, g.color, u1, v0 });
        v.push_back({ px + gw, py + gh, 0.0f, 1.0f, g.color, u1, v1 });
        v.push_back({ px,      py + gh, 0.0f, 1.0f, g.color, u0, v1 });
    }

    size_t totalVerts = 0;
    for (int i = 0; i < spanCount; ++i)
        totalVerts += spanVerts[i].size();
    slot.verts.reserve(totalVerts);
    slot.spans.reserve(static_cast<size_t>(spanCount));

    for (int i = 0; i < spanCount; ++i)
    {
        if (spanVerts[i].empty())
            continue;
        TextTexSpan sp;
        sp.tex = spanTextures[i];
        sp.tex->AddRef();
        sp.offset = static_cast<uint32_t>(slot.verts.size());
        sp.vertCount = static_cast<uint32_t>(spanVerts[i].size());
        slot.verts.insert(slot.verts.end(), spanVerts[i].begin(), spanVerts[i].end());
        slot.spans.push_back(sp);
    }
    return true;
}

static void DrawTextCached(int kind, ID3DXFont* pFont, const char* text, float x, float y, float w, float h,
                           DWORD color, DWORD outlineColor, DWORD format, float outlineDist)
{
    if (!pFont || !text || text[0] == '\0') return;
    const LARGE_INTEGER t0 = PerfLog::Now();
    const DWORD drawFormat = format | DT_NOCLIP;
    if (!s_activeRenderDevice)
    {
        EmitTextPasses(pFont, nullptr, kind, text, x, y, w, h, color, outlineColor, drawFormat, outlineDist);
        s_primitiveStatesDirty = true;
        s_texRectStatesDirty = true;
        PerfLog::AddTicks(PerfLog::g_acc.textSubmit, t0);
        return;
    }

    const size_t len = strlen(text);
    if (len < sizeof(TextDrawCacheSlot::text))
    {
        uint32_t hash = HashTextKey(text);
        hash ^= static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pFont)) * 2654435761u;
        hash ^= static_cast<uint32_t>(kind) * 2246822519u;
        hash ^= drawFormat * 3266489917u;
        hash ^= static_cast<uint32_t>(lroundf(x)) * 668265263u;
        hash ^= static_cast<uint32_t>(lroundf(y)) * 374761393u;

        const uint32_t baseIdx = hash & (TEXT_CACHE_SIZE - 1);
        const uint32_t curClock = ++s_textCacheClock;
        int targetIdx = -1;
        uint32_t oldestUse = UINT32_MAX;

        for (int probe = 0; probe < 8; ++probe)
        {
            const uint32_t idx = (baseIdx + static_cast<uint32_t>(probe)) & (TEXT_CACHE_SIZE - 1);
            TextDrawCacheSlot& cand = s_textDrawCache[idx];
            if (cand.valid && cand.font == pFont && cand.kind == kind && cand.format == drawFormat &&
                cand.x == x && cand.y == y && cand.w == w && cand.h == h &&
                cand.color == color && cand.outlineColor == outlineColor &&
                cand.outlineDist == outlineDist && strcmp(cand.text, text) == 0)
            {
                cand.lastUse = curClock;
                if (PerfLog::s_enabled) PerfLog::g_acc.glyphHits++;
                QueueCachedTextSlot(cand);
                PerfLog::AddTicks(PerfLog::g_acc.textSubmit, t0);
                return;
            }
            if (!cand.valid && targetIdx < 0)
            {
                targetIdx = static_cast<int>(idx);
            }
            else if (cand.valid && cand.lastUse < oldestUse)
            {
                oldestUse = cand.lastUse;
                if (targetIdx < 0 || s_textDrawCache[targetIdx].valid)
                    targetIdx = static_cast<int>(idx);
            }
        }

        if (targetIdx < 0)
            targetIdx = static_cast<int>(baseIdx);

        TextDrawCacheSlot& slot = s_textDrawCache[targetIdx];
        if (PerfLog::s_enabled) PerfLog::g_acc.glyphMisses++;
        ReleaseSlotGlyphs(slot);
        slot.font = pFont;
        slot.kind = kind;
        slot.x = x;
        slot.y = y;
        slot.w = w;
        slot.h = h;
        slot.outlineDist = outlineDist;
        slot.color = color;
        slot.outlineColor = outlineColor;
        slot.format = drawFormat;
        slot.lastUse = curClock;
        memcpy(slot.text, text, len + 1);

        s_captureGlyphs.clear();
        s_captureSprite.target = nullptr;
        s_captureSprite.recordOut = &s_captureGlyphs;
        s_captureSprite.aborted = false;
        EmitTextPasses(pFont, &s_captureSprite, kind, text, x, y, w, h, color, outlineColor, drawFormat, outlineDist);
        s_captureSprite.recordOut = nullptr;
        if (!s_captureSprite.aborted && BuildSlotSpansFromGlyphs(slot, s_captureGlyphs))
        {
            slot.valid = true;
            QueueCachedTextSlot(slot);
            PerfLog::AddTicks(PerfLog::g_acc.textSubmit, t0);
            return;
        }
        ReleaseSlotGlyphs(slot);
    }
    else
    {
        if (PerfLog::s_enabled) PerfLog::g_acc.glyphMisses++;
    }

    if (s_textTexBucketCount > 0)
        FlushTextBatch();
    if (BeginLegacySpriteBatch())
    {
        EmitTextPasses(pFont, s_pTextSprite, kind, text, x, y, w, h, color, outlineColor, drawFormat, outlineDist);
    }
    else
    {
        EmitTextPasses(pFont, nullptr, kind, text, x, y, w, h, color, outlineColor, drawFormat, outlineDist);
        s_primitiveStatesDirty = true;
        s_texRectStatesDirty = true;
    }
    PerfLog::AddTicks(PerfLog::g_acc.textSubmit, t0);
}

void CardHud::DrawTextWithOutline(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD outlineColor, DWORD format, float outlineDist)
{
    DrawTextCached(0, pFont, text, x, y, w, h, color, outlineColor, format, outlineDist);
}
void CardHud::DrawTextWithShadow(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format)
{
    DrawTextCached(1, pFont, text, x, y, w, h, color, 0, format, 0.0f);
}
void CardHud::DrawTextWithSoftShadow(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, BYTE shadowAlpha, DWORD format)
{
    DrawTextCached(3, pFont, text, x, y, w, h, color, D3DCOLOR_ARGB(shadowAlpha, 0, 0, 0), format, 0.0f);
}
void CardHud::DrawTextWithCrispOutline(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD outlineColor, DWORD format)
{
    DrawTextCached(2, pFont, text, x, y, w, h, color, outlineColor, format, 0.0f);
}
void CardHud::RenderMinimalistHud(IDirect3DDevice9* pDevice, CPlayerPed* pPed, float scale, float screenW)
{
    const float rightEdge = screenW - (Config::GetOffsetX() * scale);
    const float topY = Config::GetOffsetY() * scale;
    float curY = topY;
    // Arizona HUD panel width: 250px base, dynamically expands if server title is longer
    int localId = SampUtils::GetLocalPlayerId();
    std::string srvName = Config::GetServerName();
    if (Config::IsAutoServerName() || srvName.empty() || srvName == "Arizona Online")
    {
        std::string host = SampUtils::GetServerHostName();
        if (!host.empty())
            srvName = host;
        else if (srvName.empty() || srvName == "Arizona Online")
            srvName = "blue.bugged.ro";
    }
    std::string liveTime = s_liveClockTime;
    std::string liveSeconds = s_liveClockSeconds;
    if (liveTime.empty())
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        char tb[16], sb[8];
        sprintf_s(tb, "%02d:%02d", st.wHour, st.wMinute);
        sprintf_s(sb, "%02d", st.wSecond);
        liveTime = tb;
        liveSeconds = sb;
    }
    std::string strIdLabel = "ID";
    std::string strIdVal = std::to_string(localId);
    std::string strSep = "|";
    std::string strTimeVal = liveTime;
    std::string strHostVal = srvName;
    ID3DXFont* pFontLbl = s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip;
    ID3DXFont* pFontVal = s_pFontMetaVal ? s_pFontMetaVal : (s_pFontDate ? s_pFontDate : pFontLbl);
    auto measureText = [](ID3DXFont* pFont, const std::string& text) -> float {
        return MeasureTextWidthCached(pFont, text.c_str());
    };
    const bool showSeconds = Config::ShowClockSeconds();
    float wIdLbl     = measureText(pFontLbl, strIdLabel);
    float wIdVal     = measureText(pFontVal, strIdVal);
    float wSep       = measureText(pFontLbl, strSep);
    float wTimeVal   = measureText(pFontVal, strTimeVal);
    float wSecVal    = (showSeconds && s_pFontSmall) ? (14.0f * scale) : 0.0f;
    float wHostVal   = measureText(pFontVal, strHostVal);
    const float gapLabelVal = 6.0f * scale;   // Space between "ID" and number
    const float gapSep      = 12.0f * scale;  // Generous space before and after the "|" separator
    const float secGap      = 2.0f * scale;
    const bool showClock = Config::ShowClock();
    const bool showWeather = Config::ShowWeather();
    const float weathSz     = 16.0f * scale;
    const float weathGap    = 5.0f * scale;
    float metaTotalW = wIdLbl + gapLabelVal + wIdVal;
    if (showClock)
    {
        metaTotalW += gapSep + wSep + gapSep;
        if (showWeather)
            metaTotalW += weathSz + weathGap;
        metaTotalW += wTimeVal + (showSeconds ? (secGap + wSecVal) : 0.0f);
    }
    metaTotalW += gapSep + wSep + gapSep + wHostVal;
    const float minPanelW = 250.0f * scale;
    const float panelW = std::max(minPanelW, metaTotalW + 10.0f * scale);
    const float panelX = rightEdge - panelW;
    // ----------------------------------------------------------------------
    // 1. META HEADER ROW: ID <id>   |   <time>   |   <serverName>
    // ----------------------------------------------------------------------
    const float metaH = 18.0f * scale;
    float drawX = panelX + panelW - metaTotalW;
    const float labelYOff = 2.0f * scale; // align 14px label baseline with 18px value baseline
    // "ID" (dim label)
    DrawTextWithShadow(pFontLbl, strIdLabel.c_str(), drawX, curY + labelYOff, wIdLbl + 2.0f * scale, metaH,
                       D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_SINGLELINE);
    drawX += wIdLbl + gapLabelVal;
    // ID number (larger bold white)
    DrawTextWithShadow(pFontVal, strIdVal.c_str(), drawX, curY, wIdVal + 2.0f * scale, metaH,
                       COL_TEXT_WHITE, DT_LEFT | DT_SINGLELINE);
    drawX += wIdVal;
    if (showClock)
    {
        drawX += gapSep;
        // "|" separator
        DrawTextWithShadow(pFontLbl, strSep.c_str(), drawX, curY + labelYOff, wSep + 2.0f * scale, metaH,
                           D3DCOLOR_ARGB(120, 255, 255, 255), DT_LEFT | DT_SINGLELINE);
        drawX += wSep + gapSep;
        if (showWeather)
        {
            int displayHour = 12;
            if (liveTime.length() >= 2 && isdigit(static_cast<unsigned char>(liveTime[0])))
                displayHour = atoi(liveTime.c_str());
            IDirect3DTexture9* pWeathTex = GetCurrentWeatherTexture(pDevice, displayHour);
            if (pWeathTex)
            {
                DrawTexturedRect(pDevice, pWeathTex, drawX, curY + (metaH - weathSz) * 0.5f, weathSz, weathSz, 0xFFFFFFFF);
            }
            drawX += weathSz + weathGap;
        }
        // Clock time (larger bold white)
        DrawTextWithShadow(pFontVal, strTimeVal.c_str(), drawX, curY, wTimeVal + 2.0f * scale, metaH,
                           COL_TEXT_WHITE, DT_LEFT | DT_SINGLELINE);
        drawX += wTimeVal;
        if (showSeconds)
        {
            drawX += secGap;
            // Corner seconds (smaller font, top-aligned)
            DrawTextWithShadow(s_pFontSmall, liveSeconds.c_str(), drawX, curY + (1.0f * scale), wSecVal + 2.0f * scale, metaH,
                               COL_TEXT2, DT_LEFT | DT_SINGLELINE);
            drawX += wSecVal;
        }
    }
    drawX += gapSep;
    // "|" separator
    DrawTextWithShadow(pFontLbl, strSep.c_str(), drawX, curY + labelYOff, wSep + 2.0f * scale, metaH,
                       D3DCOLOR_ARGB(120, 255, 255, 255), DT_LEFT | DT_SINGLELINE);
    drawX += wSep + gapSep;
    // Server host name (larger bold white)
    DrawTextWithShadow(pFontVal, strHostVal.c_str(), drawX, curY, wHostVal + 4.0f * scale, metaH,
                       COL_TEXT_WHITE, DT_LEFT | DT_SINGLELINE);
    curY += metaH + (8.0f * scale);
    // ----------------------------------------------------------------------
    // 2. BARS SECTION: HP, AP, FOOD (Arizona capsule rounded bars)
    // ----------------------------------------------------------------------
    const float rowH = 16.0f * scale;
    const float iconSz = 14.0f * scale;
    const float labelW = 34.0f * scale;
    const float valW = 32.0f * scale;
    const float labelX = panelX + iconSz + (6.0f * scale);
    const float trackX = labelX + labelW + (4.0f * scale);
    const float valX = panelX + panelW - valW;
    const float trackW = valX - trackX - (6.0f * scale);
    const float trackH = 6.0f * scale;
    // Row 2a: HEALTH & ARMOUR (MERGED OR SEPARATE)
    if (Config::MergeHpArmour())
    {
        const float iconY = curY + (rowH - iconSz) * 0.5f;
        const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
        const float healthPct = std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
        const float armourPct = std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);

        // Icon: Shield when armour has more % (or equal), Heart when HP has more % (or armour == 0)
        const bool showShield = (pPed->m_fArmour > 0.0f) && (armourPct >= healthPct);
        if (showShield)
        {
            DrawVectorShield(pDevice, panelX, iconY, iconSz, iconSz,
                             D3DCOLOR_ARGB(255, 108, 196, 255), D3DCOLOR_ARGB(200, 0, 0, 0));
        }
        else
        {
            DrawVectorHeart(pDevice, panelX + iconSz * 0.5f, iconY + iconSz * 0.5f, iconSz * 0.5f,
                            D3DCOLOR_ARGB(255, 255, 107, 107), D3DCOLOR_ARGB(200, 0, 0, 0));
        }

        // Label
        const char* barLabel = (Config::GetHpArmourBarMode() == 2 && armourPct <= 0.0f) ? "HP" : "HP/AP";
        DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                           barLabel, labelX, curY, labelW, rowH,
                           D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        if (Config::GetHpArmourBarMode() == 2)
        {
            // Mode 2: Single 50/50 Bar (Unified continuous bar, 0px gap)
            const float trackY = curY + (rowH - trackH) * 0.5f;
            const float borderThick = (std::max)(1.0f, roundf(1.0f * scale));

            DrawFilledRect(pDevice, trackX, trackY, trackW, trackH, COL_HEALTH_BG);
            if (armourPct > 0.0f)
            {
                const float halfW = trackW * 0.5f;
                const float hpW = halfW * healthPct;
                const float apW = halfW * armourPct;

                if (hpW > 0.0f)
                    DrawFilledRect(pDevice, trackX, trackY, hpW, trackH, D3DCOLOR_ARGB(255, 255, 107, 107));
                if (apW > 0.0f)
                    DrawFilledRect(pDevice, trackX + halfW, trackY, apW, trackH, D3DCOLOR_ARGB(255, 226, 232, 240));
            }
            else if (healthPct > 0.0f)
            {
                DrawFilledRect(pDevice, trackX, trackY, trackW * healthPct, trackH, D3DCOLOR_ARGB(255, 255, 107, 107));
            }
            DrawBorderRect(pDevice, trackX - borderThick, trackY - borderThick,
                           trackW + (borderThick * 2.0f), trackH + (borderThick * 2.0f),
                           borderThick, D3DCOLOR_ARGB(255, 0, 0, 0));
        }
        else
        {
            // Mode 1: Twin strips inside the row
            const float stripH = 3.2f * scale;
            const float trackApY = curY + (rowH - (stripH * 2.0f + 1.5f * scale)) * 0.5f;
            const float trackHpY = trackApY + stripH + 1.5f * scale;

            // Top strip: Armour (AP)
            DrawPill(pDevice, trackX, trackApY, trackW, stripH, D3DCOLOR_ARGB(140, 0, 0, 0), D3DCOLOR_ARGB(50, 255, 255, 255));
            if (armourPct > 0.0f)
                DrawPill(pDevice, trackX, trackApY, trackW * armourPct, stripH, D3DCOLOR_ARGB(255, 108, 196, 255), 0);

            // Bottom strip: Health (HP)
            DrawPill(pDevice, trackX, trackHpY, trackW, stripH, D3DCOLOR_ARGB(140, 0, 0, 0), D3DCOLOR_ARGB(50, 255, 255, 255));
            if (healthPct > 0.0f)
                DrawPill(pDevice, trackX, trackHpY, trackW * healthPct, stripH, D3DCOLOR_ARGB(255, 255, 107, 107), 0);
        }

        // Numeric Values (e.g. "100/100")
        if (Config::MinShowValues())
        {
            char valBuf[32];
            int healthVal = static_cast<int>(floor(pPed->m_fHealth + 0.5f));
            int armVal = static_cast<int>(floor(pPed->m_fArmour + 0.5f));
            if (Config::GetHpArmourBarMode() == 2 && armourPct <= 0.0f)
                sprintf_s(valBuf, "%d", std::max(0, healthVal));
            else
                sprintf_s(valBuf, "%d/%d", std::max(0, healthVal), std::max(0, armVal));
            DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                               valBuf, valX - 12.0f * scale, curY, valW + 12.0f * scale, rowH,
                               COL_TEXT_WHITE, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        curY += rowH + (5.0f * scale);
    }
    else
    {
        const float iconY = curY + (rowH - iconSz) * 0.5f;
        const float trackY = curY + (rowH - trackH) * 0.5f;
        // Red Heart Icon
        DrawVectorHeart(pDevice, panelX + iconSz * 0.5f, iconY + iconSz * 0.5f, iconSz * 0.5f,
                        D3DCOLOR_ARGB(255, 255, 107, 107), D3DCOLOR_ARGB(200, 0, 0, 0));
        // "HP" Label
        DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                           "HP", labelX, curY, labelW, rowH,
                           D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        // Track Background (Pill Capsule shape with smooth border)
        DrawPill(pDevice, trackX, trackY, trackW, trackH, D3DCOLOR_ARGB(140, 0, 0, 0), D3DCOLOR_ARGB(50, 255, 255, 255));
        // HP Fill
        const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
        const float healthPct = std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
        if (healthPct > 0.0f)
        {
            DrawPill(pDevice, trackX, trackY, trackW * healthPct, trackH, D3DCOLOR_ARGB(255, 255, 107, 107), 0);
        }
        // Numeric Value (e.g. "100")
        if (Config::MinShowValues())
        {
            char valBuf[16];
            int healthVal = static_cast<int>(floor(pPed->m_fHealth + 0.5f));
            sprintf_s(valBuf, "%d", std::max(0, healthVal));
            DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                               valBuf, valX, curY, valW, rowH,
                               COL_TEXT_WHITE, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        curY += rowH + (5.0f * scale);
    }
    // Row 2b: ARMOUR (AP) - Only when not merged
    if (!Config::MergeHpArmour() && Config::MinShowArmour())
    {
        const float iconY = curY + (rowH - iconSz) * 0.5f;
        const float trackY = curY + (rowH - trackH) * 0.5f;
        // Sky Blue Shield Icon
        DrawVectorShield(pDevice, panelX, iconY, iconSz, iconSz,
                         D3DCOLOR_ARGB(255, 108, 196, 255), D3DCOLOR_ARGB(200, 0, 0, 0));
        // "AP" Label
        DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                           "AP", labelX, curY, labelW, rowH,
                           D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        // Track Background (Pill Capsule shape with smooth border)
        DrawPill(pDevice, trackX, trackY, trackW, trackH, D3DCOLOR_ARGB(140, 0, 0, 0), D3DCOLOR_ARGB(50, 255, 255, 255));
        // AP Fill
        const float armourPct = std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);
        if (armourPct > 0.0f)
        {
            DrawPill(pDevice, trackX, trackY, trackW * armourPct, trackH, D3DCOLOR_ARGB(255, 108, 196, 255), 0);
        }
        // Numeric Value (e.g. "0")
        if (Config::MinShowValues())
        {
            char valBuf[16];
            int armVal = static_cast<int>(floor(pPed->m_fArmour + 0.5f));
            sprintf_s(valBuf, "%d", std::max(0, armVal));
            DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                               valBuf, valX, curY, valW, rowH,
                               COL_TEXT_WHITE, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        curY += rowH + (5.0f * scale);
    }
    // Row 2c: SPRINT STAMINA
    if (Config::ShowStamina())
    {
        const float iconY = curY + (rowH - iconSz) * 0.5f;
        const float trackY = curY + (rowH - trackH) * 0.5f;
        // Amber/Golden Lightning Vector Icon
        DrawVectorLightning(pDevice, panelX + iconSz * 0.5f, iconY + iconSz * 0.5f, iconSz * 0.65f, iconSz * 0.95f,
                            D3DCOLOR_ARGB(255, 251, 191, 36), D3DCOLOR_ARGB(200, 0, 0, 0));
        // "STAM" Label
        DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                           "STAM", labelX, curY, labelW, rowH,
                           D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        // Track Background (Pill Capsule shape with smooth border)
        DrawPill(pDevice, trackX, trackY, trackW, trackH, D3DCOLOR_ARGB(140, 0, 0, 0), D3DCOLOR_ARGB(50, 255, 255, 255));
        // Sprint Stamina calculation (adaptive based on player data)
        static float s_maxSprintEnergy = 1.0f;
        if (pPed && pPed->m_pPlayerData)
        {
            if (pPed->m_pPlayerData->m_fTimeCanRun > s_maxSprintEnergy)
                s_maxSprintEnergy = pPed->m_pPlayerData->m_fTimeCanRun;
        }
        float rawSprint = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fTimeCanRun : 1.0f;
        float sprintPct = std::clamp(rawSprint / (s_maxSprintEnergy > 0.0f ? s_maxSprintEnergy : 1.0f), 0.0f, 1.0f);
        // Stamina Fill
        if (sprintPct > 0.0f)
        {
            DrawPill(pDevice, trackX, trackY, trackW * sprintPct, trackH, D3DCOLOR_ARGB(255, 251, 191, 36), 0);
        }
        // Value e.g. "100"
        if (Config::MinShowValues())
        {
            char valBuf[16];
            sprintf_s(valBuf, "%d", static_cast<int>(round(sprintPct * 100.0f)));
            DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                               valBuf, valX, curY, valW, rowH,
                               COL_TEXT_WHITE, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        curY += rowH + (6.0f * scale);
    }
    // Row 2d: OXYGEN / BREATH BAR (ONLY VISIBLE WHEN SUBMERGED)
    static DWORD s_cardLastSubmergedTick = 0;
    const bool isCardSubmerged = IsPlayerPedSubmerged(pPed);
    const DWORD cardNowTick = GetTickCount();
    if (isCardSubmerged) s_cardLastSubmergedTick = cardNowTick;
    float cardBreathRatio = 1.0f;
    bool showCardBreath = false;
    if (Config::ShowBreath() && (isCardSubmerged || (cardNowTick - s_cardLastSubmergedTick) < 2500))
    {
        const float cardMaxBreath = GetPlayerMaxBreath();
        const float cardRawBreath = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fBreath : cardMaxBreath;
        cardBreathRatio = std::clamp(cardRawBreath / cardMaxBreath, 0.0f, 1.0f);
        showCardBreath = isCardSubmerged || (cardBreathRatio < 0.99f);
    }
    if (showCardBreath)
    {
        const float iconY = curY + (rowH - iconSz) * 0.5f;
        const float trackY = curY + (rowH - trackH) * 0.5f;
        DWORD breathCol = D3DCOLOR_ARGB(255, 56, 189, 248);
        if (cardBreathRatio <= 0.20f && ((GetTickCount() / 250) % 2 == 0))
            breathCol = D3DCOLOR_ARGB(255, 239, 68, 68);
        DrawVectorOxygen(pDevice, panelX + iconSz * 0.5f, iconY + iconSz * 0.5f, iconSz * 0.45f, breathCol, D3DCOLOR_ARGB(200, 0, 0, 0));
        DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                           "OXY", labelX, curY, labelW, rowH,
                           D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawPill(pDevice, trackX, trackY, trackW, trackH, D3DCOLOR_ARGB(140, 0, 0, 0), D3DCOLOR_ARGB(50, 255, 255, 255));
        if (cardBreathRatio > 0.0f)
        {
            DrawPill(pDevice, trackX, trackY, trackW * cardBreathRatio, trackH, breathCol, 0);
        }
        if (Config::MinShowValues())
        {
            char valBuf[16];
            sprintf_s(valBuf, "%d", static_cast<int>(round(cardBreathRatio * 100.0f)));
            DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                               valBuf, valX, curY, valW, rowH,
                               (cardBreathRatio <= 0.20f ? breathCol : COL_TEXT_WHITE), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        curY += rowH + (6.0f * scale);
    }
    // ----------------------------------------------------------------------
    // 3. WEAPON AMMO ROW (Fnarias Arizona HUD Style: .icon-ammo + AMMO + clip / total)
    // ----------------------------------------------------------------------
    CWeapon* pWeapon = pPed->GetWeapon();
    const int weaponType = pWeapon ? static_cast<int>(pWeapon->m_eWeaponType) : 0;
    const unsigned int clipAmmo = pWeapon ? pWeapon->m_nAmmoInClip : 0;
    const unsigned int totalAmmo = pWeapon ? pWeapon->m_nAmmoTotal : 0;
    if (Config::MinShowAmmo() && weaponType > 1 && totalAmmo > 0)
    {
        // Bullet cartridge vector icon (Fnarias #CFCFCF icon-ammo)
        DrawVectorBullet(pDevice, panelX + iconSz * 0.5f, curY + rowH * 0.5f,
                         10.0f * scale, 14.0f * scale,
                         D3DCOLOR_ARGB(255, 207, 207, 207), D3DCOLOR_ARGB(200, 0, 0, 0));
        // "AMMO" label in muted uppercase
        DrawTextWithShadow(s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip,
                           "AMMO", labelX, curY, labelW, rowH,
                           D3DCOLOR_ARGB(200, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        // Ammo values (bold white clip / dim separator / dim total)
        ID3DXFont* pFontVal = s_pFontWeaponClip ? s_pFontWeaponClip : s_pFontLabel;
        if (clipAmmo > 0 && totalAmmo > clipAmmo)
        {
            char clipBuf[16], totalBuf[16];
            sprintf_s(clipBuf, "%u", clipAmmo);
            const char* sepBuf = " / ";
            sprintf_s(totalBuf, "%u", totalAmmo - clipAmmo);
            float wClip = MeasureTextWidthCached(pFontVal, clipBuf);
            float wSep = MeasureTextWidthCached(pFontVal, sepBuf);
            float wTot = MeasureTextWidthCached(pFontVal, totalBuf);
            float totalAmmoW = wClip + wSep + wTot;
            float ax = panelX + panelW - totalAmmoW;
            DrawTextWithShadow(pFontVal, clipBuf, ax, curY, wClip + 4.0f * scale, rowH,
                               COL_TEXT_WHITE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            ax += wClip;
            DrawTextWithShadow(pFontVal, sepBuf, ax, curY, wSep + 4.0f * scale, rowH,
                               D3DCOLOR_ARGB(140, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            ax += wSep;
            DrawTextWithShadow(pFontVal, totalBuf, ax, curY, wTot + 4.0f * scale, rowH,
                               D3DCOLOR_ARGB(180, 255, 255, 255), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
        else
        {
            char totalBuf[16];
            sprintf_s(totalBuf, "%u", totalAmmo);
            DrawTextWithShadow(pFontVal, totalBuf, panelX, curY, panelW, rowH,
                               COL_TEXT_WHITE, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        curY += rowH + (6.0f * scale);
    }
    // ----------------------------------------------------------------------
    // 4. WANTED STARS ROW (ahud-wanted)
    // ----------------------------------------------------------------------
    if (Config::ShowStars())
    {
        int wanted = GetPlayerWantedLevelSafe(pPed);
        const float starSz = 14.0f * scale;
        const float starGap = 5.0f * scale;
        const float totalStarsW = 6.0f * starSz + 5.0f * starGap;
        const float starsStartX = panelX + panelW - totalStarsW;
        for (int i = 0; i < 6; ++i)
        {
            float sx = starsStartX + i * (starSz + starGap);
            float sy = curY + starSz * 0.5f;
            if (i < wanted)
            {
                // Active Wanted Star: Vibrant Gold with black outline
                DrawVectorStar(pDevice, sx + starSz * 0.5f, sy, starSz * 0.5f,
                               D3DCOLOR_ARGB(255, 255, 196, 44), D3DCOLOR_ARGB(255, 0, 0, 0));
            }
            else
            {
                // Inactive Wanted Star: Dim translucent white with dark outline
                DrawVectorStar(pDevice, sx + starSz * 0.5f, sy, starSz * 0.5f,
                               D3DCOLOR_ARGB(70, 255, 255, 255), D3DCOLOR_ARGB(180, 0, 0, 0));
            }
        }
        curY += starSz + (7.0f * scale);
    }
    // ----------------------------------------------------------------------
    // 5. MONEY ROW (ahud-money): "$ 191 934"
    // ----------------------------------------------------------------------
    if (Config::MinShowMoney())
    {
        CPlayerInfo* pInfo = pPed->GetPlayerInfoForThisPlayerPed();
        const int money = pInfo ? pInfo->m_nMoney : CWorld::Players[0].m_nMoney;
        std::string moneyStr = "$ " + FormatMoneySpaces(money);
        const float moneyH = 26.0f * scale;
        DrawTextWithOutline(s_pFontMoney, moneyStr.c_str(),
                            panelX, curY, panelW, moneyH,
                            D3DCOLOR_ARGB(255, 105, 220, 96), D3DCOLOR_ARGB(255, 0, 0, 0),
                            DT_RIGHT | DT_SINGLELINE, 2.0f * scale);
        curY += moneyH + (4.0f * scale);
    }
    // ----------------------------------------------------------------------
    // 7. WEATHER ROW: [icon] 7°C Sibiu
    // ----------------------------------------------------------------------
    // (IRL city weather row disabled for full offline mod)
    RenderAdminReportsBadge(pDevice, rightEdge, curY, scale);
}
void CardHud::RenderGta6Hud(IDirect3DDevice9* pDevice, CPlayerPed* pPed, float scale, float screenW)
{
    const float rightEdge = screenW - (Config::GetOffsetX() * scale);
    float curY = Config::GetOffsetY() * scale;
    struct DeferredHudText
    {
        ID3DXFont* font;
        char text[96];
        float x, y, w, h;
        DWORD color, outlineColor, format;
    };
    DeferredHudText deferredTexts[24];
    int deferredCount = 0;
    auto QueueText = [&](ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD col, DWORD outCol, DWORD fmt) {
        if (!f || !txt || !txt[0]) return;
        if (deferredCount >= 24)
        {
            DrawTextWithCrispOutline(f, txt, x, y, w, h, col, outCol, fmt);
            return;
        }
        DeferredHudText& d = deferredTexts[deferredCount++];
        d.font = f;
        strcpy_s(d.text, txt);
        d.x = x; d.y = y; d.w = w; d.h = h;
        d.color = col; d.outlineColor = outCol; d.format = fmt;
    };
    // ----------------------------------------------------------------------
    // 0. SERVER & DATE/CLOCK IDENTITY (Date, Clock, Hostname)
    // ----------------------------------------------------------------------
    std::string srvName = Config::GetServerName();
    if (Config::IsAutoServerName() || srvName.empty() || srvName == "Arizona Online")
    {
        std::string host = SampUtils::GetServerHostName();
        if (!host.empty())
            srvName = host;
        else if (srvName.empty() || srvName == "Arizona Online")
            srvName = "blue.bugged.ro";
    }
    std::string liveTime = s_liveClockTime;
    std::string liveSeconds = s_liveClockSeconds;
    std::string liveDate = s_liveClockDate;
    if (liveTime.empty() || liveSeconds.empty() || liveDate.empty())
    {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        if (liveTime.empty())
        {
            char tb[16];
            sprintf_s(tb, "%02d:%02d", st.wHour, st.wMinute);
            liveTime = tb;
        }
        if (liveSeconds.empty())
        {
            char sb[8];
            sprintf_s(sb, "%02d", st.wSecond);
            liveSeconds = sb;
        }
        if (liveDate.empty())
        {
            char db[16];
            sprintf_s(db, "%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
            liveDate = db;
        }
    }
    if (!s_liveClockDate.empty())
    {
        for (char& ch : liveDate)
            if (ch == '/') ch = '.';
    }
    std::string strDateVal = liveDate;
    std::string strSep = "|";
    std::string strTimeVal = liveTime;
    std::string strHostVal = srvName;
    ID3DXFont* pFontLbl = s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip;
    ID3DXFont* pFontVal = s_pFontMetaVal ? s_pFontMetaVal : (s_pFontDate ? s_pFontDate : pFontLbl);
    auto measureText = [](ID3DXFont* pFont, const std::string& text) -> float {
        return MeasureTextWidthCached(pFont, text.c_str());
    };
    const bool showSeconds = Config::ShowClockSeconds();
    float wDateVal   = measureText(pFontVal, strDateVal);
    float wSep       = measureText(pFontVal, strSep);
    float wTimeVal   = measureText(pFontVal, strTimeVal);
    float wSecVal    = (showSeconds && s_pFontSmall) ? std::max(14.0f * scale, measureText(s_pFontSmall, "88")) : 0.0f;
    float wHostVal   = measureText(pFontVal, strHostVal);
    const float gapSep      = 10.0f * scale;
    const float secGap      = 2.0f * scale;
    const bool showClock = Config::ShowClock();
    const bool showWeather = Config::ShowWeather();
    const float weathSz     = 16.0f * scale;
    const float weathGap    = 5.0f * scale;
    float metaTotalW = wDateVal;
    if (showClock)
    {
        metaTotalW += gapSep + wSep + gapSep;
        if (showWeather)
            metaTotalW += weathSz + weathGap;
        metaTotalW += wTimeVal + (showSeconds ? (secGap + wSecVal) : 0.0f);
    }
    metaTotalW += gapSep + wSep + gapSep + wHostVal;
    const float metaPanelW = std::max(212.0f * scale, metaTotalW + 8.0f * scale);
    const float metaPanelX = rightEdge - metaPanelW;
    // Draw Meta Header Row (crisp dark outline)
    const float metaH = 19.0f * scale;
    const DWORD COL_META_OUTLINE = D3DCOLOR_ARGB(210, 0, 0, 0);
    float drawX = metaPanelX + metaPanelW - metaTotalW;
    QueueText(pFontVal, strDateVal.c_str(), drawX, curY, wDateVal + 2.0f * scale, metaH,
              COL_TEXT_WHITE, COL_META_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawX += wDateVal;
    if (showClock)
    {
        drawX += gapSep;
        QueueText(pFontVal, strSep.c_str(), drawX, curY, wSep + 2.0f * scale, metaH,
                  D3DCOLOR_ARGB(170, 255, 255, 255), COL_META_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        drawX += wSep + gapSep;
        if (showWeather)
        {
            int displayHour = 12;
            if (liveTime.length() >= 2 && isdigit(static_cast<unsigned char>(liveTime[0])))
                displayHour = atoi(liveTime.c_str());
            IDirect3DTexture9* pWeathTex = GetCurrentWeatherTexture(pDevice, displayHour);
            if (pWeathTex)
            {
                const float weathDrawSz = 16.0f * scale;
                const float wy = curY + (metaH - weathDrawSz) * 0.5f;
                DrawTexturedRect(pDevice, pWeathTex, drawX + 1.0f * scale, wy + 1.0f * scale, weathDrawSz, weathDrawSz, D3DCOLOR_ARGB(160, 0, 0, 0));
                DrawTexturedRect(pDevice, pWeathTex, drawX, wy, weathDrawSz, weathDrawSz, 0xFFFFFFFF);
            }
            drawX += weathSz + weathGap;
        }
        QueueText(pFontVal, strTimeVal.c_str(), drawX, curY, wTimeVal + 2.0f * scale, metaH,
                  COL_TEXT_WHITE, COL_META_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        drawX += wTimeVal;
        if (showSeconds)
        {
            drawX += secGap;
            QueueText(s_pFontSmall, liveSeconds.c_str(), drawX, curY + (1.0f * scale), wSecVal + 2.0f * scale, metaH,
                      COL_TEXT2, COL_META_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            drawX += wSecVal;
        }
    }
    drawX += gapSep;
    QueueText(pFontVal, strSep.c_str(), drawX, curY, wSep + 2.0f * scale, metaH,
              D3DCOLOR_ARGB(170, 255, 255, 255), COL_META_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    drawX += wSep + gapSep;
    QueueText(pFontVal, strHostVal.c_str(), drawX, curY, wHostVal + 4.0f * scale, metaH,
              COL_TEXT_WHITE, COL_META_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    curY += metaH + (6.0f * scale);

    // Compact SixHUD status block width (always anchored cleanly to rightEdge)
    const float panelW = 196.0f * scale;
    const float panelX = rightEdge - panelW;

    const DWORD COL_SIX_HP        = D3DCOLOR_ARGB(255, 245, 172, 198); // #F5ACC6 Vice pastel pink
    const DWORD COL_SIX_HP_TRACK  = D3DCOLOR_ARGB(185, 42, 24, 32);    // Muted dark plum unfilled track
    const DWORD COL_SIX_HP_LOST   = D3DCOLOR_ARGB(230, 200, 58, 62);   // #C83A3E smooth damage trail
    const DWORD COL_SIX_ARMOUR    = D3DCOLOR_ARGB(255, 170, 198, 236); // #AAC6EC Vice ice/slate blue
    const DWORD COL_SIX_AP_TRACK  = D3DCOLOR_ARGB(185, 22, 28, 40);
    const DWORD COL_SIX_STAMINA   = D3DCOLOR_ARGB(255, 112, 227, 207); // #70E3CF Vice mint/aqua
    const DWORD COL_SIX_ST_TRACK  = D3DCOLOR_ARGB(185, 18, 38, 36);
    const DWORD COL_SIX_OXYGEN    = D3DCOLOR_ARGB(255, 112, 227, 207); // #70E3CF matching aqua
    const DWORD COL_SIX_BADGE_BG  = D3DCOLOR_ARGB(225, 18, 20, 26);
    const DWORD COL_SIX_BAR_BOR   = D3DCOLOR_ARGB(240, 8, 8, 12);      // Crisp dark rectangular border
    const float borderT = (std::max)(1.0f, roundf(1.5f * scale));

    // ----------------------------------------------------------------------
    // 1. WANTED STARS ROW (Crisp white SixHUD stars, right-aligned when > 0)
    // ----------------------------------------------------------------------
    if (Config::ShowStars())
    {
        int wanted = GetPlayerWantedLevelSafe(pPed);
        if (wanted > 0)
        {
            const float starSz = 16.0f * scale;
            const float starGap = 4.5f * scale;
            const float totalStarsW = static_cast<float>(wanted) * starSz + static_cast<float>(wanted - 1) * starGap;
            const float starsStartX = rightEdge - totalStarsW;
            for (int i = 0; i < wanted; ++i)
            {
                float sx = starsStartX + i * (starSz + starGap);
                float sy = curY + starSz * 0.5f;
                DrawVectorStar(pDevice, sx + starSz * 0.5f, sy, starSz * 0.52f,
                               D3DCOLOR_ARGB(255, 242, 242, 240), D3DCOLOR_ARGB(240, 0, 0, 0));
            }
            curY += starSz + (5.0f * scale);
        }
    }
    // ----------------------------------------------------------------------
    // 2. MONEY ROW: "$191,934" (#F4F4F2) + Circular Green Wallet Badge
    // ----------------------------------------------------------------------
    if (Config::MinShowMoney())
    {
        CPlayerInfo* pInfo = pPed->GetPlayerInfoForThisPlayerPed();
        const int money = pInfo ? pInfo->m_nMoney : CWorld::Players[0].m_nMoney;
        static int s_cachedSixMoneyVal = INT_MIN;
        static std::string s_cachedSixMoneyStr;
        if (money != s_cachedSixMoneyVal)
        {
            s_cachedSixMoneyVal = money;
            s_cachedSixMoneyStr = FormatMoneyCommas(money);
        }
        const float moneyH = 26.0f * scale;
        const float ww = 15.0f * scale;
        const float wh = 10.5f * scale;
        const float wx = rightEdge - ww;
        const float wy = curY + (moneyH - wh) * 0.5f;

        // Crisp green wallet icon directly next to cash (no circle background)
        DrawFilledRect(pDevice, wx, wy, ww, wh, D3DCOLOR_ARGB(255, 134, 232, 166));
        DrawFilledRect(pDevice, wx + ww * 0.54f, wy + wh * 0.24f, ww * 0.46f, wh * 0.52f, D3DCOLOR_ARGB(255, 92, 194, 126));
        DrawFilledRect(pDevice, wx + ww * 0.72f, wy + wh * 0.39f, (std::max)(1.5f, 1.8f * scale), (std::max)(1.5f, 1.8f * scale), D3DCOLOR_ARGB(255, 244, 244, 242));
        DrawBorderRect(pDevice, wx - borderT * 0.5f, wy - borderT * 0.5f, ww + borderT, wh + borderT, borderT, COL_SIX_BAR_BOR);

        ID3DXFont* pMoneyFont = s_pFontMoney ? s_pFontMoney : pFontVal;
        const float moneyRight = wx - (7.0f * scale);
        QueueText(pMoneyFont, s_cachedSixMoneyStr.c_str(),
                  panelX - 90.0f * scale, curY, (moneyRight - (panelX - 90.0f * scale)), moneyH,
                  D3DCOLOR_ARGB(255, 244, 244, 242), D3DCOLOR_ARGB(235, 0, 0, 0),
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        curY += moneyH + (6.0f * scale);
    }
    // ----------------------------------------------------------------------
    // 3. SIXHUD / GTA 6 RECTANGULAR STATUS BARS (No percentage numbers!)
    // ----------------------------------------------------------------------
    const float badgeSz = 19.0f * scale;
    const float badgeR = badgeSz * 0.5f;
    const float barH = 12.0f * scale;
    const float badgeBarGap = 6.0f * scale;
    const float barW = panelW - badgeSz - badgeBarGap;
    const float badgeX = panelX + badgeR;
    const float barX = panelX + badgeSz + badgeBarGap;
    const float rowSpacing = 23.0f * scale;

    auto DrawSixBadge = [&](float cy) {
        DrawCircleSolid(pDevice, badgeX, cy, badgeR, COL_SIX_BAR_BOR, 48);
        DrawCircleSolid(pDevice, badgeX, cy, badgeR - borderT, COL_SIX_BADGE_BG, 48);
    };

    auto DrawSixRectBar = [&](float x, float y, float w, float h, float pct, DWORD fillCol, DWORD trackBgCol,
                              float trailPct, DWORD trailCol, bool showHalfTick) {
        pct = std::clamp(pct, 0.0f, 1.0f);
        trailPct = std::clamp(trailPct, 0.0f, 1.0f);
        const float fx = x + borderT;
        const float fy = y + borderT;
        const float fw = (std::max)(0.0f, w - borderT * 2.0f);
        const float fh = (std::max)(1.0f, h - borderT * 2.0f);

        // Rectangular track fill (matching SixHUD sharp corners + dark border)
        DrawFilledRect(pDevice, fx, fy, fw, fh, trackBgCol);

        // Optional smooth damage trail behind primary fill
        if (trailPct > pct + 0.004f && fw > 1.0f)
        {
            DrawFilledRect(pDevice, fx, fy, fw * trailPct, fh, trailCol);
        }

        // Primary rectangular fill
        if (pct > 0.002f && fw > 1.0f)
        {
            DrawFilledRect(pDevice, fx, fy, fw * pct, fh, fillCol);
        }

        // Centered 50% vertical divider tick (Health bar only: crisp white stripe with dark flanking edges)
        if (showHalfTick && fh > 2.0f)
        {
            const float midX = x + w * 0.5f;
            const float darkW = (std::max)(3.0f, roundf(3.0f * scale));
            const float whiteW = (std::max)(1.0f, roundf(1.2f * scale));
            DrawFilledRect(pDevice, midX - darkW * 0.5f, fy, darkW, fh, COL_SIX_BAR_BOR);
            DrawFilledRect(pDevice, midX - whiteW * 0.5f, fy, whiteW, fh, D3DCOLOR_ARGB(245, 244, 244, 242));
        }

        // Crisp dark rectangular outer border
        DrawBorderRect(pDevice, x, y, w, h, borderT, COL_SIX_BAR_BOR);
    };

    // Smooth Health Damage Trail state (SixHUD HealthLost #C83A3E)
    static float s_sixHpTrail = 1.0f;
    static DWORD s_sixHpTrailTick = 0;
    const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
    const float healthPct = std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
    const float armourPct = std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);
    {
        const DWORD now = GetTickCount();
        const float dt = (s_sixHpTrailTick == 0) ? 0.016f : std::clamp((now - s_sixHpTrailTick) / 1000.0f, 0.0f, 0.1f);
        s_sixHpTrailTick = now;
        if (healthPct >= s_sixHpTrail)
            s_sixHpTrail = healthPct;
        else
            s_sixHpTrail = (std::max)(healthPct, s_sixHpTrail - dt * 0.45f);
    }
    const bool isLowHp = (healthPct > 0.0f && healthPct <= 0.20f);
    const bool lowHpFlash = isLowHp && (((GetTickCount() / 260) % 2) == 0);
    const DWORD hpActiveCol = lowHpFlash ? COL_SIX_HP_LOST : COL_SIX_HP;

    // Row A: HEALTH (& optional merged ARMOUR)
    if (Config::MergeHpArmour())
    {
        const float rowY = curY;
        const float cy = rowY + badgeR;
        const float trackY = cy - barH * 0.5f;

        DrawSixBadge(cy);
        const bool showShield = (pPed->m_fArmour > 0.0f) && (armourPct >= healthPct);
        if (showShield)
            DrawVectorShield(pDevice, badgeX - 4.4f * scale, cy - 5.0f * scale, 8.8f * scale, 10.0f * scale, COL_SIX_ARMOUR, 0);
        else
            DrawVectorHeart(pDevice, badgeX, cy - 0.5f * scale, 4.6f * scale, hpActiveCol, 0);

        if (Config::GetHpArmourBarMode() == 2)
        {
            // Mode 2: Unified 50/50 sharp rectangular bar (HP left, AP right + centered divider)
            const float fx = barX + borderT;
            const float fy = trackY + borderT;
            const float fw = (std::max)(0.0f, barW - borderT * 2.0f);
            const float fh = (std::max)(1.0f, barH - borderT * 2.0f);
            const float halfFw = fw * 0.5f;
            DrawFilledRect(pDevice, fx, fy, halfFw, fh, COL_SIX_HP_TRACK);
            DrawFilledRect(pDevice, fx + halfFw, fy, halfFw, fh, COL_SIX_AP_TRACK);
            if (healthPct > 0.002f)
                DrawFilledRect(pDevice, fx, fy, halfFw * healthPct, fh, hpActiveCol);
            if (armourPct > 0.002f)
                DrawFilledRect(pDevice, fx + halfFw, fy, halfFw * armourPct, fh, COL_SIX_ARMOUR);
            const float midX = barX + barW * 0.5f;
            const float darkW = (std::max)(3.0f, roundf(3.0f * scale));
            const float whiteW = (std::max)(1.0f, roundf(1.2f * scale));
            DrawFilledRect(pDevice, midX - darkW * 0.5f, fy, darkW, fh, COL_SIX_BAR_BOR);
            DrawFilledRect(pDevice, midX - whiteW * 0.5f, fy, whiteW, fh, D3DCOLOR_ARGB(245, 244, 244, 242));
            DrawBorderRect(pDevice, barX, trackY, barW, barH, borderT, COL_SIX_BAR_BOR);
        }
        else if (pPed->m_fArmour > 0.0f)
        {
            // Mode 1: Twin stacked rectangular strips (Armour top, Health bottom)
            const float stripH = 6.5f * scale;
            const float stripGap = 2.0f * scale;
            const float topStripY = cy - (stripH + stripGap * 0.5f);
            const float botStripY = topStripY + stripH + stripGap;
            DrawSixRectBar(barX, topStripY, barW, stripH, armourPct, COL_SIX_ARMOUR, COL_SIX_AP_TRACK, 0.0f, 0, false);
            DrawSixRectBar(barX, botStripY, barW, stripH, healthPct, hpActiveCol, COL_SIX_HP_TRACK, s_sixHpTrail, COL_SIX_HP_LOST, true);
        }
        else
        {
            DrawSixRectBar(barX, trackY, barW, barH, healthPct, hpActiveCol, COL_SIX_HP_TRACK, s_sixHpTrail, COL_SIX_HP_LOST, true);
        }
        curY += rowSpacing;
    }
    else
    {
        const float rowY = curY;
        const float cy = rowY + badgeR;
        const float trackY = cy - barH * 0.5f;

        DrawSixBadge(cy);
        DrawVectorHeart(pDevice, badgeX, cy - 0.5f * scale, 4.6f * scale, hpActiveCol, 0);
        DrawSixRectBar(barX, trackY, barW, barH, healthPct, hpActiveCol, COL_SIX_HP_TRACK, s_sixHpTrail, COL_SIX_HP_LOST, true);
        curY += rowSpacing;
    }

    // Row B: ARMOUR BAR (Slate/Ice Blue Shield & Sharp Rectangular Bar)
    if (!Config::MergeHpArmour() && Config::MinShowArmour() && pPed->m_fArmour > 0.0f)
    {
        const float rowY = curY;
        const float cy = rowY + badgeR;
        const float trackY = cy - barH * 0.5f;

        DrawSixBadge(cy);
        DrawVectorShield(pDevice, badgeX - 4.4f * scale, cy - 5.0f * scale, 8.8f * scale, 10.0f * scale, COL_SIX_ARMOUR, 0);
        DrawSixRectBar(barX, trackY, barW, barH, armourPct, COL_SIX_ARMOUR, COL_SIX_AP_TRACK, 0.0f, 0, false);
        curY += rowSpacing;
    }

    // Row C: SPRINT STAMINA BAR (Vice Mint Lightning & Sharp Rectangular Bar)
    if (Config::ShowStamina())
    {
        const float rowY = curY;
        const float cy = rowY + badgeR;
        const float trackY = cy - barH * 0.5f;

        static float s_maxSprintEnergyGta6 = 1.0f;
        if (pPed && pPed->m_pPlayerData)
        {
            if (pPed->m_pPlayerData->m_fTimeCanRun > s_maxSprintEnergyGta6)
                s_maxSprintEnergyGta6 = pPed->m_pPlayerData->m_fTimeCanRun;
        }
        float rawSprint = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fTimeCanRun : 1.0f;
        float sprintPct = std::clamp(rawSprint / (s_maxSprintEnergyGta6 > 0.0f ? s_maxSprintEnergyGta6 : 1.0f), 0.0f, 1.0f);

        DrawSixBadge(cy);
        DrawVectorLightning(pDevice, badgeX, cy, 5.8f * scale, 9.2f * scale, COL_SIX_STAMINA, 0);
        DrawSixRectBar(barX, trackY, barW, barH, sprintPct, COL_SIX_STAMINA, COL_SIX_ST_TRACK, 0.0f, 0, false);
        curY += rowSpacing;
    }

    // Row D: OXYGEN / BREATH BAR (ONLY VISIBLE WHEN SUBMERGED)
    static DWORD s_minLastSubmergedTick = 0;
    const bool isMinSubmerged = IsPlayerPedSubmerged(pPed);
    const DWORD sixNowTick = GetTickCount();
    if (isMinSubmerged) s_minLastSubmergedTick = sixNowTick;
    float minBreathRatio = 1.0f;
    bool showSixBreath = false;
    if (Config::ShowBreath() && (isMinSubmerged || (sixNowTick - s_minLastSubmergedTick) < 2500))
    {
        const float minMaxBreath = GetPlayerMaxBreath();
        const float minRawBreath = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fBreath : minMaxBreath;
        minBreathRatio = std::clamp(minRawBreath / minMaxBreath, 0.0f, 1.0f);
        showSixBreath = isMinSubmerged || (minBreathRatio < 0.99f);
    }
    if (showSixBreath)
    {
        const float rowY = curY;
        const float cy = rowY + badgeR;
        const float trackY = cy - barH * 0.5f;
        DWORD breathCol = COL_SIX_OXYGEN;
        if (minBreathRatio <= 0.20f && ((sixNowTick / 250) % 2 == 0))
            breathCol = COL_SIX_HP_LOST;

        DrawSixBadge(cy);
        DrawVectorOxygen(pDevice, badgeX, cy, 4.6f * scale, breathCol, 0);
        DrawSixRectBar(barX, trackY, barW, barH, minBreathRatio, breathCol, COL_SIX_ST_TRACK, 0.0f, 0, false);
        curY += rowSpacing;
    }
    // ----------------------------------------------------------------------
    // 4. WEAPON ICON & AMMO ROW (SixHUD space-separated "16  12" style)
    // ----------------------------------------------------------------------
    {
        CWeapon* pWeapon = pPed->GetWeapon();
        const int weaponType = pWeapon ? static_cast<int>(pWeapon->m_eWeaponType) : 0;
        const unsigned int clipAmmo = pWeapon ? pWeapon->m_nAmmoInClip : 0;
        const unsigned int totalAmmo = pWeapon ? pWeapon->m_nAmmoTotal : 0;

        if (weaponType > 0)
        {
            IDirect3DTexture9* pWpnTex = GetWeaponTexture(pDevice, pPed);
            const float iconH = 34.0f * scale;
            float drawW = iconH;
            float drawH = iconH;

            if (pWpnTex)
            {
                UINT texW = 0, texH = 0;
                if (GetTextureDimensionsCached(pWpnTex, texW, texH))
                {
                    const float aspect = static_cast<float>(texW) / static_cast<float>(texH);
                    if (aspect > 1.05f)
                    {
                        drawW = (std::min)(86.0f * scale, iconH * aspect);
                        drawH = drawW / aspect;
                    }
                    else if (aspect < 0.95f)
                    {
                        drawH = iconH;
                        drawW = iconH * aspect;
                    }
                }
            }

            const float rowY = curY + 2.0f * scale;
            const float iconX = rightEdge - drawW;
            const float iconY = rowY + (iconH - drawH) * 0.5f;

            if (pWpnTex)
            {
                DrawTexturedRect(pDevice, pWpnTex, iconX + 1.5f * scale, iconY + 1.5f * scale, drawW, drawH, D3DCOLOR_ARGB(140, 0, 0, 0));
                DrawTexturedRect(pDevice, pWpnTex, iconX, iconY, drawW, drawH, 0xFFFFFFFF);
            }

            if (Config::MinShowAmmo() && weaponType > 1 && totalAmmo > 0)
            {
                ID3DXFont* pClipFont = s_pFontWeaponClip ? s_pFontWeaponClip : pFontVal;
                ID3DXFont* pResFont = s_pFontSmall ? s_pFontSmall : pFontLbl;
                const float ammoRight = iconX - 8.0f * scale;

                if (clipAmmo > 0 && totalAmmo > clipAmmo)
                {
                    char clipBuf[16], resBuf[24];
                    sprintf_s(clipBuf, "%u", clipAmmo);
                    sprintf_s(resBuf, "  %u", totalAmmo - clipAmmo);

                    const float wRes = measureText(pResFont, resBuf);
                    const float wClip = measureText(pClipFont, clipBuf);
                    const float resX = ammoRight - wRes;
                    const float clipX = resX - wClip;

                    QueueText(pClipFont, clipBuf, clipX - 2.0f * scale, rowY, wClip + 4.0f * scale, iconH,
                              D3DCOLOR_ARGB(255, 240, 240, 236), D3DCOLOR_ARGB(215, 0, 0, 0), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                    QueueText(pResFont, resBuf, resX, rowY + 1.0f * scale, wRes + 4.0f * scale, iconH,
                              D3DCOLOR_ARGB(220, 184, 188, 200), D3DCOLOR_ARGB(200, 0, 0, 0), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                }
                else
                {
                    char totBuf[16];
                    sprintf_s(totBuf, "%u", totalAmmo);
                    const float wTot = measureText(pClipFont, totBuf);
                    QueueText(pClipFont, totBuf, ammoRight - wTot - 4.0f * scale, rowY, wTot + 6.0f * scale, iconH,
                              D3DCOLOR_ARGB(255, 240, 240, 236), D3DCOLOR_ARGB(215, 0, 0, 0), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                }
            }
            curY += iconH + (4.0f * scale);
        }
    }
    for (int i = 0; i < deferredCount; ++i)
    {
        const DeferredHudText& d = deferredTexts[i];
        DrawTextWithCrispOutline(d.font, d.text, d.x, d.y, d.w, d.h, d.color, d.outlineColor, d.format);
    }
    RenderAdminReportsBadge(pDevice, rightEdge, curY, scale);
}
void CardHud::RenderCardHud(IDirect3DDevice9* pDevice, CPlayerPed* pPed, float scale, float screenW)
{
    // ======================================================================
    // MODERN GTA SAN ANDREAS HUD GEOMETRY
    // Top Row: Fist/Weapon Icon immediately next to Ammo, Date & Clock
    // Underneath: Health Bar (flush with fist) -> Armour Bar -> Money -> Weather
    // ======================================================================
    const float rightEdge = screenW - (Config::GetOffsetX() * scale);
    const float topY = Config::GetOffsetY() * scale;
    const float dateH = 15.0f * scale;
    const float clockH = 38.0f * scale;
    const float fistSz = 48.0f * scale;
    const float fistGap = 8.0f * scale;
    // Check weapon & ammo status
    CWeapon* pWeapon = pPed->GetWeapon();
    const int weaponType = pWeapon ? static_cast<int>(pWeapon->m_eWeaponType) : 0;
    const unsigned int clipAmmo = pWeapon ? pWeapon->m_nAmmoInClip : 0;
    const unsigned int totalAmmo = pWeapon ? pWeapon->m_nAmmoTotal : 0;
    // Extract live server date & time (or fallback to local time)
    std::string liveTime = s_liveClockTime;
    std::string liveSeconds = s_liveClockSeconds;
    std::string liveDate = s_liveClockDate;
    if (liveTime.empty() || liveSeconds.empty() || liveDate.empty())
    {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        if (liveTime.empty())
        {
            char tb[16];
            sprintf_s(tb, "%02d:%02d", st.wHour, st.wMinute);
            liveTime = tb;
        }
        if (liveSeconds.empty())
        {
            char sb[8];
            sprintf_s(sb, "%02d", st.wSecond);
            liveSeconds = sb;
        }
        if (liveDate.empty())
        {
            char db[16];
            sprintf_s(db, "%02d.%02d.%04d", st.wDay, st.wMonth, st.wYear);
            liveDate = db;
        }
    }
    // Measure live clock and date text width so fist sits right next to date/clock
    const float clockTextW = MeasureTextWidthCached(s_pFontClock, liveTime.c_str());
    float headerW = clockTextW;
    const float dateW = MeasureTextWidthCached(s_pFontDate, liveDate.c_str());
    if (dateW > headerW) headerW = dateW;
    if (Config::ShowWeather())
    {
        float weathSz = 22.0f * scale;
        if (clockTextW + weathSz + 8.0f * scale > headerW)
            headerW = clockTextW + weathSz + 8.0f * scale;
    }
    if (headerW < 75.0f * scale) headerW = 95.0f * scale;
    const float headerLeftX = rightEdge - headerW;
    const float fistX = Config::ShowClock() ? (headerLeftX - fistSz - fistGap) : (rightEdge - fistSz);
    const float fistY = Config::ShowClock() ? (topY + (dateH + clockH - fistSz) * 0.5f) : topY;
    // Bar bounds are bound flush with the fist and right edge
    const float barX = Config::ShowClock() ? fistX : (rightEdge - 145.0f * scale);
    const float barW = rightEdge - barX;
    // Optional Weapon Container Box
    if (Config::ShowWeaponBox())
    {
        const float pad = 4.0f * scale;
        DrawRoundedRect(pDevice, fistX - pad, fistY - pad, fistSz + pad * 2.0f, fistSz + pad * 2.0f, 6.0f * scale, COL_BOX_BG);
        DrawBorderRect(pDevice, fistX - pad, fistY - pad, fistSz + pad * 2.0f, fistSz + pad * 2.0f, 1.2f * scale, COL_BOX_BOR);
    }
    // Render Fist / Weapon Icon
    IDirect3DTexture9* pActiveIcon = GetWeaponTexture(pDevice, pPed);
    if (pActiveIcon)
    {
        float drawW = fistSz;
        float drawH = fistSz;
        float drawX = fistX;
        float drawY = fistY;
        UINT texW = 0, texH = 0;
        if (weaponType > 0 && GetTextureDimensionsCached(pActiveIcon, texW, texH))
        {
            float aspect = static_cast<float>(texW) / static_cast<float>(texH);
            if (aspect > 1.05f)
            {
                drawW = fistSz;
                drawH = fistSz / aspect;
                drawX = fistX;
                drawY = fistY + (fistSz - drawH) * 0.5f;
            }
            else if (aspect < 0.95f)
            {
                drawH = fistSz;
                drawW = fistSz * aspect;
                drawX = fistX + (fistSz - drawW) * 0.5f;
                drawY = fistY;
            }
        }
        DrawTexturedRect(pDevice, pActiveIcon, drawX, drawY, drawW, drawH, 0xFFFFFFFF);
    }
    // Weapon Ammo Display (positioned to the left of the weapon icon so HUD never jumps/shifts)
    if (Config::MinShowAmmo() && weaponType > 1 && totalAmmo > 0)
    {
        char ammoBuf[32];
        if (clipAmmo > 0 && totalAmmo > clipAmmo)
            sprintf_s(ammoBuf, "%d / %d", clipAmmo, totalAmmo - clipAmmo);
        else
            sprintf_s(ammoBuf, "%d", totalAmmo);
        float calcW = MeasureTextWidthCached(s_pFontWeaponClip, ammoBuf);
        if (calcW < 25.0f * scale) calcW = 25.0f * scale;
        const float ammoW = calcW + 4.0f * scale;
        const float ammoH = 16.0f * scale;
        const float ammoX = fistX - ammoW - (6.0f * scale);
        const float ammoY = fistY + (fistSz - ammoH) * 0.5f;
        DrawTextWithOutline(s_pFontWeaponClip, ammoBuf, ammoX, ammoY, ammoW, ammoH,
                            COL_TEXT_WHITE, COL_OUTLINE, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, 1.5f * scale);
    }
    // 1. DATE & TIME STACK
    float curY = topY;
    if (Config::ShowClock())
    {
        // Date (e.g. "27.05.2026")
        DrawTextWithOutline(s_pFontDate, liveDate.c_str(), barX, curY, barW, dateH, COL_TEXT_WHITE, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE, 1.5f * scale);
        curY += dateH;
        // Weather icon (placed directly to the left of clock digits)
        if (Config::ShowWeather())
        {
            int displayHour = 12;
            if (liveTime.length() >= 2 && isdigit(static_cast<unsigned char>(liveTime[0])))
                displayHour = atoi(liveTime.c_str());
            IDirect3DTexture9* pWeathTex = GetCurrentWeatherTexture(pDevice, displayHour);
            if (pWeathTex)
            {
                const float weathSz = 22.0f * scale;
                const float weathX = (barX + barW - clockTextW) - weathSz - (6.0f * scale);
                const float weathY = curY + (clockH - weathSz) * 0.5f - (2.0f * scale);
                DrawTexturedRect(pDevice, pWeathTex, weathX, weathY, weathSz, weathSz, 0xFFFFFFFF);
            }
        }
        // Clock (e.g. "16:52" with small corner seconds "42")
        const bool showSeconds = Config::ShowClockSeconds();
        // The main clock time digits are ALWAYS right-aligned to barX + barW (never shifted left!)
        DrawTextWithOutline(s_pFontClock, liveTime.c_str(), barX, curY - 2.0f * scale, barW, clockH,
                            COL_TEXT_WHITE, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE, 2.0f * scale);

        // When seconds are enabled, display them in the empty margin to the right (never pushes or jitters the clock!)
        if (showSeconds)
        {
            ID3DXFont* pFontSec = s_pFontWeaponClip ? s_pFontWeaponClip : s_pFontLabel;
            if (pFontSec)
            {
                const float secX = (barX + barW) + (4.0f * scale);
                const float secY = curY + (2.0f * scale);
                const float secW = 24.0f * scale;
                DrawTextWithOutline(pFontSec, liveSeconds.c_str(), secX, secY, secW, 16.0f * scale,
                                    COL_TEXT2, COL_OUTLINE, DT_LEFT | DT_SINGLELINE, 1.5f * scale);
            }
        }
        curY += clockH + 4.0f * scale;
    }
    else
    {
        curY += fistSz + 6.0f * scale;
    }
    // ----------------------------------------------------------------------
    // 2. HEALTH & ARMOUR BARS (MERGED OR SEPARATE)
    // ----------------------------------------------------------------------
    if (Config::MergeHpArmour())
    {
        if (Config::GetHpArmourBarMode() == 2)
        {
            // Mode 2: Single 50/50 Bar
            const float barH = 11.0f * scale;
            const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
            const float healthPct = std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
            const float armourPct = std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);

            DrawFilledRect(pDevice, barX, curY, barW, barH, COL_HEALTH_BG);

            if (armourPct > 0.0f)
            {
                const float halfW = barW * 0.5f;
                const float hpW = halfW * healthPct;
                const float apW = halfW * armourPct;

                if (hpW > 0.0f)
                    DrawFilledRect(pDevice, barX, curY, hpW, barH, COL_HEALTH_FILL);
                if (apW > 0.0f)
                    DrawFilledRect(pDevice, barX + halfW, curY, apW, barH, COL_ARMOUR_FILL);
            }
            else if (healthPct > 0.0f)
            {
                DrawFilledRect(pDevice, barX, curY, barW * healthPct, barH, COL_HEALTH_FILL);
            }

            const float borderThick = (std::max)(1.0f, roundf(1.2f * scale));
            DrawBorderRect(pDevice, barX - borderThick, curY - borderThick,
                           barW + (borderThick * 2.0f), barH + (borderThick * 2.0f),
                           borderThick, D3DCOLOR_ARGB(255, 0, 0, 0));

            curY += barH + 4.0f * scale;
        }
        else
        {
            // Mode 1: Twin Strips
            const float barH = 13.0f * scale;
            const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
            const float healthPct = std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
            const float armourPct = std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);

            // Combined outer frame
            DrawFilledRect(pDevice, barX, curY, barW, barH, D3DCOLOR_ARGB(255, 12, 12, 16));
            DrawBorderRect(pDevice, barX - 1.2f * scale, curY - 1.2f * scale, barW + 2.4f * scale, barH + 2.4f * scale, 1.2f * scale, D3DCOLOR_ARGB(255, 0, 0, 0));

            // Top half: Armour (5.5px)
            const float topH = 5.5f * scale;
            DrawFilledRect(pDevice, barX, curY, barW, topH, COL_ARMOUR_BG);
            if (armourPct > 0.0f)
                DrawFilledRect(pDevice, barX, curY, barW * armourPct, topH, COL_ARMOUR_FILL);

            // Hairline divider
            DrawFilledRect(pDevice, barX, curY + topH, barW, 1.0f * scale, D3DCOLOR_ARGB(200, 0, 0, 0));

            // Bottom half: Health (6.5px)
            const float botY = curY + topH + 1.0f * scale;
            const float botH = barH - (topH + 1.0f * scale);
            DrawFilledRect(pDevice, barX, botY, barW, botH, COL_HEALTH_BG);
            if (healthPct > 0.0f)
                DrawFilledRect(pDevice, barX, botY, barW * healthPct, botH, COL_HEALTH_FILL);

            curY += barH + 4.0f * scale;
        }
    }
    else
    {
        const float barH = 11.0f * scale;
        const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
        const float healthPct = std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
        DrawFilledRect(pDevice, barX, curY, barW, barH, COL_HEALTH_BG);
        DrawBorderRect(pDevice, barX - 1.2f * scale, curY - 1.2f * scale, barW + 2.4f * scale, barH + 2.4f * scale, 1.2f * scale, D3DCOLOR_ARGB(255, 0, 0, 0));
        if (healthPct > 0.0f)
        {
            DrawFilledRect(pDevice, barX, curY, barW * healthPct, barH, COL_HEALTH_FILL);
        }
        curY += barH + 4.0f * scale;
    }
    // ----------------------------------------------------------------------
    // 3. ARMOUR BAR (Silver / White) - Only when not merged
    // ----------------------------------------------------------------------
    if (!Config::MergeHpArmour())
    {
        const float armH = 8.0f * scale;
        const float armourPct = std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);
        if (Config::MinShowArmour() && armourPct > 0.0f)
        {
            DrawFilledRect(pDevice, barX, curY, barW, armH, COL_ARMOUR_BG);
            DrawBorderRect(pDevice, barX - 1.2f * scale, curY - 1.2f * scale, barW + 2.4f * scale, armH + 2.4f * scale, 1.2f * scale, D3DCOLOR_ARGB(255, 0, 0, 0));
            DrawFilledRect(pDevice, barX, curY, barW * armourPct, armH, COL_ARMOUR_FILL);
            curY += armH + 5.0f * scale;
        }
        else
        {
            curY += 2.0f * scale;
        }
    }
    // OXYGEN / BREATH BAR (ONLY VISIBLE WHEN SUBMERGED)
    static DWORD s_gta6LastSubmergedTick = 0;
    const bool isGta6Submerged = IsPlayerPedSubmerged(pPed);
    if (isGta6Submerged) s_gta6LastSubmergedTick = GetTickCount();
    const float gta6MaxBreath = GetPlayerMaxBreath();
    const float gta6RawBreath = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fBreath : gta6MaxBreath;
    const float gta6BreathRatio = std::clamp(gta6RawBreath / gta6MaxBreath, 0.0f, 1.0f);
    if (Config::ShowBreath() && (isGta6Submerged || (gta6BreathRatio < 0.99f && (GetTickCount() - s_gta6LastSubmergedTick) < 2500)))
    {
        const float oxyH = 8.0f * scale;
        DWORD breathCol = D3DCOLOR_ARGB(255, 56, 189, 248);
        if (gta6BreathRatio <= 0.20f && ((GetTickCount() / 250) % 2 == 0))
            breathCol = D3DCOLOR_ARGB(255, 239, 68, 68);
        DrawFilledRect(pDevice, barX, curY, barW, oxyH, D3DCOLOR_ARGB(180, 10, 25, 35));
        DrawBorderRect(pDevice, barX - 1.2f * scale, curY - 1.2f * scale, barW + 2.4f * scale, oxyH + 2.4f * scale, 1.2f * scale, D3DCOLOR_ARGB(255, 0, 0, 0));
        DrawFilledRect(pDevice, barX, curY, barW * gta6BreathRatio, oxyH, breathCol);
        curY += oxyH + 5.0f * scale;
    }
    // ----------------------------------------------------------------------
    // 3b. WANTED STARS (Standard HUD)
    // ----------------------------------------------------------------------
    if (Config::ShowStars())
    {
        int wanted = GetPlayerWantedLevelSafe(pPed);
        const float starSz = 14.0f * scale;
        const float starGap = 4.5f * scale;
        const float totalStarsW = 6.0f * starSz + 5.0f * starGap;
        const float starsStartX = rightEdge - totalStarsW;
        for (int i = 0; i < 6; ++i)
        {
            float sx = starsStartX + i * (starSz + starGap);
            float sy = curY + starSz * 0.5f;
            if (i < wanted)
            {
                // Active Wanted Star: Vibrant Gold (#FFC42C) with solid black outline
                DrawVectorStar(pDevice, sx + starSz * 0.5f, sy, starSz * 0.5f,
                               D3DCOLOR_ARGB(255, 255, 196, 44), D3DCOLOR_ARGB(255, 0, 0, 0));
            }
            else
            {
                // Inactive Wanted Star: Dim translucent white with dark outline
                DrawVectorStar(pDevice, sx + starSz * 0.5f, sy, starSz * 0.5f,
                               D3DCOLOR_ARGB(70, 255, 255, 255), D3DCOLOR_ARGB(180, 0, 0, 0));
            }
        }
        curY += starSz + (6.0f * scale);
    }
    // ----------------------------------------------------------------------
    // 4. MONEY ROW: $2,641,845
    // ----------------------------------------------------------------------
    if (Config::MinShowMoney())
    {
        CPlayerInfo* pInfo = pPed->GetPlayerInfoForThisPlayerPed();
        const int money = pInfo ? pInfo->m_nMoney : CWorld::Players[0].m_nMoney;
        std::string moneyStr = FormatMoneyCommas(money);
        const float moneyH = 28.0f * scale;
        DrawTextWithOutline(s_pFontMoney, moneyStr.c_str(), barX, curY, barW, moneyH, COL_MONEY_GREEN, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE, 2.0f * scale);
        curY += moneyH + 4.0f * scale;
    }
    // ----------------------------------------------------------------------
    // 5. WEATHER ROW: SUNNY  ☀️  32°
    // ----------------------------------------------------------------------
    // (IRL city weather row disabled for full offline mod)
    RenderAdminReportsBadge(pDevice, rightEdge, curY, scale);
}
static const char* GetWeaponDisplayName(int weaponType)
{
    switch (weaponType)
    {
    case 0:  return "Unarmed (Fist)";
    case 1:  return "Brass Knuckles";
    case 2:  return "Golf Club";
    case 3:  return "Nightstick";
    case 4:  return "Knife";
    case 5:  return "Baseball Bat";
    case 6:  return "Shovel";
    case 7:  return "Pool Cue";
    case 8:  return "Katana";
    case 9:  return "Chainsaw";
    case 10: return "Purple Dildo";
    case 11: return "Dildo";
    case 12: return "Vibrator";
    case 13: return "Silver Vibrator";
    case 14: return "Flowers";
    case 15: return "Cane";
    case 16: return "Grenade";
    case 17: return "Teargas";
    case 18: return "Molotov Cocktail";
    case 22: return "9mm Pistol";
    case 23: return "Silenced Pistol";
    case 24: return "Desert Eagle";
    case 25: return "Shotgun";
    case 26: return "Sawn-off Shotgun";
    case 27: return "Combat Shotgun";
    case 28: return "Micro SMG (Uzi)";
    case 29: return "MP5";
    case 30: return "AK-47";
    case 31: return "M4 Carbine";
    case 32: return "Tec-9";
    case 33: return "Country Rifle";
    case 34: return "Sniper Rifle";
    case 35: return "Rocket Launcher";
    case 36: return "Heat-Seeking RPG";
    case 37: return "Flamethrower";
    case 38: return "Minigun";
    case 39: return "Satchel Charge";
    case 40: return "Detonator";
    case 41: return "Spraycan";
    case 42: return "Fire Extinguisher";
    case 43: return "Camera";
    case 44: return "Nightvision";
    case 45: return "Thermal Goggles";
    case 46: return "Parachute";
    default: return "Weapon";
    }
}
static int s_rpgCurrentFps = 0;

void CardHud::RecordFpsFrame()
{
    static LARGE_INTEGER s_freq = { 0 };
    static LONGLONG s_lastDisplayTick = 0;
    static std::deque<LONGLONG> s_frameTicks;

    if (s_freq.QuadPart == 0)
        QueryPerformanceFrequency(&s_freq);

    LARGE_INTEGER curTime;
    QueryPerformanceCounter(&curTime);
    const LONGLONG now = curTime.QuadPart;

    // Reset history after pauses, loading screens, or alt-tab stalls (> 1.5s gap)
    if (!s_frameTicks.empty())
    {
        const double gapSec = static_cast<double>(now - s_frameTicks.back()) / static_cast<double>(s_freq.QuadPart);
        if (gapSec > 1.5)
        {
            s_frameTicks.clear();
            s_lastDisplayTick = 0;
        }
    }

    s_frameTicks.push_back(now);

    // 1.0-second sliding QPC window matching RTSS / MSI Afterburner / SkyGFX frame rate measurement
    const LONGLONG windowTicks = s_freq.QuadPart;
    while (s_frameTicks.size() > 2 && (now - s_frameTicks.front()) > windowTicks)
    {
        s_frameTicks.pop_front();
    }

    const double sinceDisplay = (s_lastDisplayTick == 0)
        ? 1.0
        : static_cast<double>(now - s_lastDisplayTick) / static_cast<double>(s_freq.QuadPart);

    if (sinceDisplay >= 0.25 && s_frameTicks.size() >= 2)
    {
        const double span = static_cast<double>(s_frameTicks.back() - s_frameTicks.front()) / static_cast<double>(s_freq.QuadPart);
        const double minSpan = (s_lastDisplayTick == 0) ? 0.10 : 0.20;
        if (span >= minSpan)
        {
            int fps = static_cast<int>(round(static_cast<double>(s_frameTicks.size() - 1) / span));
            s_rpgCurrentFps = std::clamp(fps, 0, 999);
            s_lastDisplayTick = now;
        }
    }
}

void CardHud::RenderRpgHud(IDirect3DDevice9* pDevice, CPlayerPed* pPed, float scale, float screenW)
{
    // ======================================================================
    // RPG FLOATING HUD (.ASI) — EXACT RECREATION OF HTML SPECIFICATION
    // - Top Micro Row: [144 FPS] pill (centered) + "20/12/2025 18:45"
    // - Main Header Cluster:
    //     Left: Row A (ID #3  Players 372/1000)
    //           Row B (Weather Moon/Sun SVG + TIME / 18:45 tightly stacked)
    //     Right: 54x54 Floating Mascot Avatar (Grove snapback when unarmed; Weapon icon when firearm held)
    // - Aligned 38x38px Right-Hand Icon Box Stack:
    //     Row 1: Cash ("Cash" + floating delta + [($)] 282.600 + dark box with [$] badge)
    //     Row 2: Health ("HEALTH 100%" + 140x7px capsule bar + dark box with 16x16 red SVG heart)
    //            Heart icon vertically centered with left text and bar!
    //     Row 3: Armour (when > 0: "ARMOUR 100%" + 140x7px capsule bar + dark box with 16x16 silver SVG shield)
    //     Row 4: Weapon (ONLY when weaponType > 0 / firearm equipped: Name + ammo 7 / 35 + weapon box)
    //     Row 5: Wanted (when wanted > 0: "Wanted Level" + stars + dark box with 16x16 gold star badge)
    // ======================================================================
    EnsureRpgTextures(pDevice);
    constexpr DWORD COL_HEALTH_FILL = D3DCOLOR_ARGB(255, 239, 68, 68);   // Vibrant Red (#ef4444)
    constexpr DWORD COL_ARMOUR_FILL = D3DCOLOR_ARGB(255, 226, 232, 240); // Sleek Silver/Steel (#e2e8f0)
    constexpr DWORD COL_TEXT_WHITE  = D3DCOLOR_ARGB(255, 255, 255, 255);
    constexpr DWORD COL_TEXT_MUTED  = D3DCOLOR_ARGB(255, 197, 203, 218); // #C5CBDA Silver labels
    constexpr DWORD COL_OUTLINE     = D3DCOLOR_ARGB(235, 0, 0, 0);       // Crisp 1px Outline / Text Drop Shadow
    constexpr DWORD COL_BOX_BG      = D3DCOLOR_ARGB(195, 12, 12, 16);    // Dark 38x38 Right Icon Square (#0C0C10 @ 76%)
    constexpr DWORD COL_BOX_BOR     = D3DCOLOR_ARGB(36, 255, 255, 255);  // Subtle 1px Glass Highlight Border (14% white)
    const float rightEdge = screenW - (Config::GetOffsetX() * scale);
    float curY = Config::GetOffsetY() * scale;
    // Check weapon & ammo status
    CWeapon* pWeapon = pPed->GetWeapon();
    const int weaponType = pWeapon ? static_cast<int>(pWeapon->m_eWeaponType) : 0;
    const unsigned int clipAmmo = pWeapon ? pWeapon->m_nAmmoInClip : 0;
    const unsigned int totalAmmo = pWeapon ? pWeapon->m_nAmmoTotal : 0;
    // Extract live server date, time & seconds (only fetch local clock if any field is missing)
    char tb[16], sb[8], db[16];
    const char* liveTime = nullptr;
    size_t liveTimeLen = 0;
    const char* liveSeconds = nullptr;
    const char* liveDate = nullptr;
    SYSTEMTIME st = {};
    bool haveLocalTime = false;
    auto EnsureLocalTime = [&]() -> const SYSTEMTIME& {
        if (!haveLocalTime)
        {
            GetLocalTime(&st);
            haveLocalTime = true;
        }
        return st;
    };
    if (!s_liveClockTime.empty())
    {
        liveTime = s_liveClockTime.c_str();
        liveTimeLen = s_liveClockTime.size();
    }
    else
    {
        const SYSTEMTIME& lt = EnsureLocalTime();
        sprintf_s(tb, "%02d:%02d", lt.wHour, lt.wMinute);
        liveTime = tb;
        liveTimeLen = strlen(tb);
    }
    if (!s_liveClockSeconds.empty())
    {
        liveSeconds = s_liveClockSeconds.c_str();
    }
    else
    {
        const SYSTEMTIME& lt = EnsureLocalTime();
        sprintf_s(sb, "%02d", lt.wSecond);
        liveSeconds = sb;
    }
    if (!s_liveClockDate.empty())
    {
        liveDate = s_liveClockDate.c_str();
    }
    else
    {
        const SYSTEMTIME& lt = EnsureLocalTime();
        sprintf_s(db, "%02d/%02d/%04d", lt.wDay, lt.wMonth, lt.wYear);
        liveDate = db;
    }
    const float hudW = 340.0f * scale;
    const float hudLeftX = rightEdge - hudW;
    struct DeferredRpgText
    {
        ID3DXFont* font;
        char text[64];
        float x, y, w, h;
        DWORD color, outlineColor, format;
    };
    DeferredRpgText deferredTexts[36];
    int deferredCount = 0;
    auto QueueCrispText = [&](ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD col, DWORD outCol, DWORD fmt) {
        if (!f || !txt || !txt[0]) return;
        if (deferredCount >= 36)
        {
            DrawTextWithCrispOutline(f, txt, x, y, w, h, col, outCol, fmt);
            return;
        }
        DeferredRpgText& d = deferredTexts[deferredCount++];
        d.font = f;
        strcpy_s(d.text, txt);
        d.x = x; d.y = y; d.w = w; d.h = h;
        d.color = col; d.outlineColor = outCol; d.format = fmt;
    };
    // ------------------------------------------------------------------
    // 1 + 2. LAYOUT HEADER COORDINATES & DRAW TEXTURES FIRST (batching all header text!)
    // ------------------------------------------------------------------
    const bool showHeaderClock = Config::ShowClock();
    const float microH = 15.0f * scale;
    const float microY = curY;
    if (showHeaderClock)
        curY += microH + (8.0f * scale);

    const float mascotSz = 54.0f * scale; // Fixed slot height
    const float mascotW  = 46.0f * scale; // Fixed slot width (same max width for mascots, fists, and weapons)
    const float slotW    = mascotW;
    const float slotH    = mascotSz;
    const float mascotY  = curY;
    const float slotCx   = rightEdge - (slotW * 0.5f);
    const float slotCy   = mascotY + (slotH * 0.5f);
    const float infoRight = rightEdge - slotW - (12.0f * scale);

    // 2a. Floating Avatar (Grove mascot when unarmed; weapon icon when firearm held)
    IDirect3DTexture9* pActiveIcon = nullptr;
    if (weaponType > 0)
    {
        pActiveIcon = GetWeaponTexture(pDevice, pPed);
    }
    else
    {
        IDirect3DTexture9* pRpgTex = GetRpgMascotTexture(pDevice, Config::GetRpgMascotStyle());
        pActiveIcon = pRpgTex ? pRpgTex : GetFistTexture(pDevice);
    }
    if (pActiveIcon)
    {
        float drawW = slotW;
        float drawH = slotH;
        UINT texW = 0, texH = 0;
        if (GetTextureDimensionsCached(pActiveIcon, texW, texH))
        {
            float texAspect = static_cast<float>(texW) / static_cast<float>(texH);
            const float slotAspect = slotW / slotH; // 46 / 54 ~= 0.8519
            if (weaponType > 0)
            {
                if (texAspect > slotAspect)
                {
                    drawW = slotW;
                    drawH = slotW / texAspect;
                }
                else
                {
                    drawH = slotH;
                    drawW = slotH * texAspect;
                }
            }
            else if (fabsf(texAspect - slotAspect) > 0.05f)
            {
                if (texAspect > slotAspect)
                {
                    drawW = slotW;
                    drawH = slotW / texAspect;
                }
                else
                {
                    drawH = slotH;
                    drawW = slotH * texAspect;
                }
            }
        }
        const float iconX = slotCx - drawW * 0.5f;
        const float iconY = slotCy - drawH * 0.5f;
        DrawTexturedRect(pDevice, pActiveIcon, iconX, iconY, drawW, drawH, 0xFFFFFFFF);
        if (weaponType <= 0)
        {
            const int animMode = Config::GetRpgAnimMode();
            if (animMode == 1 || animMode == 2 || animMode == 4)
            {
                IDirect3DTexture9* pBorderTex = GetRpgBorderTexture(pDevice, Config::GetRpgMascotStyle());
                if (pBorderTex)
                {
                    int bMode = (animMode == 2) ? 2 : 1;
                    DrawBorderLightEffect(pDevice, pBorderTex, iconX, iconY, drawW, drawH, scale, bMode);
                }
            }
            if (animMode == 3 || animMode == 4)
            {
                DrawSheenEffect(pDevice, pActiveIcon, iconX, iconY, drawW, drawH, scale);
            }
        }
    }

    const float rowAY = mascotY + (4.0f * scale);
    const float rowAH = 14.0f * scale;
    const float rowBY = rowAY + rowAH + (1.5f * scale);
    ID3DXFont* pFontTimeLbl = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
    ID3DXFont* pFontDigits  = s_pFontWeaponClip ? s_pFontWeaponClip : s_pFontLabel;
    const bool showSeconds = Config::ShowClockSeconds();
    float wTimeLbl = MeasureTextWidthCached(pFontTimeLbl, "TIME");
    float wTimeVal = MeasureTextWidthCached(pFontDigits, liveTime);
    float timeBlockW = std::max(wTimeLbl, wTimeVal);
    if (timeBlockW < 38.0f * scale) timeBlockW = 38.0f * scale;
    const float timeBlockX = infoRight - timeBlockW;

    // Draw Weather icon BEFORE header text so Micro + Row A + Row B share ONE text batch!
    if (Config::ShowWeatherRpg())
    {
        int displayHour = 0;
        if (liveTimeLen >= 2 && isdigit(static_cast<unsigned char>(liveTime[0])))
            displayHour = atoi(liveTime);
        else
            displayHour = EnsureLocalTime().wHour;
        IDirect3DTexture9* pWeathTex = GetCurrentWeatherTexture(pDevice, displayHour);
        if (pWeathTex)
        {
            const float maxWeathSz = 22.0f * scale;
            float weathW = maxWeathSz;
            float weathH = maxWeathSz;
            UINT wTexW = 0, wTexH = 0;
            if (GetTextureDimensionsCached(pWeathTex, wTexW, wTexH))
            {
                float aspect = static_cast<float>(wTexW) / static_cast<float>(wTexH);
                if (aspect > 1.0f) { weathW = maxWeathSz; weathH = maxWeathSz / aspect; }
                else               { weathH = maxWeathSz; weathW = maxWeathSz * aspect; }
            }
            const float weathGap = 6.0f * scale;
            const float weathX = timeBlockX - weathGap - weathW;
            const float weathY = rowBY + (26.0f * scale - weathH) * 0.5f;
            DrawTexturedRect(pDevice, pWeathTex, weathX, weathY, weathW, weathH, 0xFFFFFFFF);
        }
    }

    // Top Micro Row text
    if (showHeaderClock)
    {
        ID3DXFont* pFontMicro = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
        char mainDateTime[64];
        sprintf_s(mainDateTime, "%s %s", liveDate, liveTime);
        if (showSeconds)
        {
            const float secSlotW = 18.0f * scale;
            const float mainRight = rightEdge - secSlotW;
            QueueCrispText(pFontMicro, mainDateTime,
                           mainRight - (220.0f * scale), microY, 220.0f * scale, microH,
                           D3DCOLOR_ARGB(245, 245, 245, 247), COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
            char secStr[16];
            sprintf_s(secStr, ":%s", liveSeconds);
            QueueCrispText(pFontMicro, secStr,
                           mainRight, microY, secSlotW, microH,
                           COL_TEXT2, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        }
        else
        {
            QueueCrispText(pFontMicro, mainDateTime,
                           rightEdge - (220.0f * scale), microY, 220.0f * scale, microH,
                           D3DCOLOR_ARGB(245, 245, 245, 247), COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
        }
    }

    // 2b. Row A: ID #3  Players 372/1000
    int playerId = SampUtils::GetLocalPlayerId();
    char idNumBuf[16];
    sprintf_s(idNumBuf, "#%d", (playerId >= 0 ? playerId : 0));
    int onlineCount = SampUtils::GetOnlinePlayersCount();
    char playBuf[32];
    if (onlineCount > 0) sprintf_s(playBuf, "%d/1000", onlineCount);
    else                 sprintf_s(playBuf, "1/1000");
    ID3DXFont* pFontHdr = s_pFontLabel ? s_pFontLabel : s_pFontWeaponClip;
    float wIdLbl = MeasureTextWidthCached(pFontHdr, "ID");
    float wIdVal = MeasureTextWidthCached(pFontHdr, idNumBuf);
    float wPlLbl = MeasureTextWidthCached(pFontHdr, "Players");
    float wPlVal = MeasureTextWidthCached(pFontHdr, playBuf);
    const float spInner = 3.0f * scale;
    const float spGroup = 10.0f * scale;
    const float totalRowAW = wIdLbl + spInner + wIdVal + spGroup + wPlLbl + spInner + wPlVal;
    float curRowAX = infoRight - totalRowAW;
    QueueCrispText(pFontHdr, "ID", curRowAX, rowAY, wIdLbl + 2.0f, rowAH, COL_TEXT_WHITE, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
    curRowAX += wIdLbl + spInner;
    QueueCrispText(pFontHdr, idNumBuf, curRowAX, rowAY, wIdVal + 2.0f, rowAH, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
    curRowAX += wIdVal + spGroup;
    QueueCrispText(pFontHdr, "Players", curRowAX, rowAY, wPlLbl + 2.0f, rowAH, COL_TEXT_WHITE, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
    curRowAX += wPlLbl + spInner;
    QueueCrispText(pFontHdr, playBuf, curRowAX, rowAY, wPlVal + 2.0f, rowAH, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);

    // 2c. Row B: Stacked TIME and 18:45
    QueueCrispText(pFontTimeLbl, "TIME",
                   timeBlockX, rowBY, timeBlockW, 11.0f * scale,
                   COL_TEXT_MUTED, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
    const float digitsY = rowBY + (10.0f * scale);
    QueueCrispText(pFontDigits, liveTime,
                   timeBlockX, digitsY, timeBlockW, 16.0f * scale,
                   COL_TEXT_WHITE, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
    if (showSeconds && s_pFontSmall)
    {
        const float secX = infoRight + (2.5f * scale);
        const float secY = digitsY + (1.0f * scale);
        const float secBoxW = 16.0f * scale;
        QueueCrispText(s_pFontSmall, liveSeconds,
                       secX, secY, secBoxW, 11.0f * scale,
                       COL_TEXT2, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
    }
    curY = mascotY + mascotSz + (6.0f * scale);
    // ------------------------------------------------------------------
    // 3. ALIGNED ROWS STACK:
    //    Right-side column of sleek 26x26px dark icon boxes at (boxX, boxY)
    //    Left side: Tight 2-row content with minimal vertical gap
    //    Every row's vertical center is centerY = curY + boxSize * 0.5f!
    // ------------------------------------------------------------------
    const float boxSize = 26.0f * scale;
    const float boxX    = rightEdge - boxSize;
    const float textEnd = boxX - (8.0f * scale);
    const float rowH    = 26.0f * scale;
    const float rowGap  = 6.0f * scale;
    auto DrawRowBox = [&](float y) {
        DrawRoundedRect(pDevice, boxX, y, boxSize, boxSize, 6.0f * scale, COL_BOX_BG);
        DrawRoundedBorder(pDevice, boxX, y, boxSize, boxSize, 6.0f * scale, 1.0f * scale, COL_BOX_BOR);
    };
    // --- ROW 1: CASH ---
    if (Config::MinShowMoney())
    {
        const float centerY = curY + boxSize * 0.5f;
        DrawRowBox(curY);
        // Icon inside box: compact 15x15 circular cash badge with bold black $
        const float iconSz = 15.0f * scale;
        if (s_pRpgCashTexture)
        {
            DrawTexturedRect(pDevice, s_pRpgCashTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
        }
        else
        {
            DrawCircleSolid(pDevice, boxX + boxSize * 0.5f, centerY, iconSz * 0.5f, 0xFFFFFFFF, 20);
            if (s_pFontSmall)
            {
                QueueCrispText(s_pFontSmall, "$", boxX + (boxSize - 8.0f * scale) * 0.5f, centerY - 5.0f * scale,
                               8.0f * scale, 10.0f * scale, D3DCOLOR_ARGB(255, 12, 12, 16), 0, DT_CENTER | DT_SINGLELINE);
            }
        }
        // Cash amount
        CPlayerInfo* pInfo = pPed->GetPlayerInfoForThisPlayerPed();
        const int money = pInfo ? pInfo->m_nMoney : CWorld::Players[0].m_nMoney;
        static int s_cachedRpgMoneyVal = INT_MIN;
        static std::string s_cachedRpgMoneyStr;
        if (money != s_cachedRpgMoneyVal)
        {
            s_cachedRpgMoneyVal = money;
            s_cachedRpgMoneyStr = FormatMoneyDots(money);
        }
        const std::string& moneyStr = s_cachedRpgMoneyStr;
        static bool s_rpgMoneyInited = false;
        static int s_rpgLastMoney = 0;
        static int s_rpgCashDelta = 0;
        static LARGE_INTEGER s_qpcFreq = { 0 };
        static LONGLONG s_rpgCashDeltaQpc = 0;
        if (!s_rpgMoneyInited)
        {
            s_rpgMoneyInited = true;
            s_rpgLastMoney = money;
        }
        else if (money != s_rpgLastMoney)
        {
            if (s_qpcFreq.QuadPart == 0)
                QueryPerformanceFrequency(&s_qpcFreq);
            LARGE_INTEGER nowQpc;
            QueryPerformanceCounter(&nowQpc);
            s_rpgCashDelta = money - s_rpgLastMoney;
            s_rpgLastMoney = money;
            s_rpgCashDeltaQpc = nowQpc.QuadPart;
        }
        double deltaElapsed = 999.0;
        if (s_rpgCashDelta != 0 && s_rpgCashDeltaQpc != 0 && s_qpcFreq.QuadPart > 0)
        {
            LARGE_INTEGER nowQpc;
            QueryPerformanceCounter(&nowQpc);
            deltaElapsed = static_cast<double>(nowQpc.QuadPart - s_rpgCashDeltaQpc) / static_cast<double>(s_qpcFreq.QuadPart);
            if (deltaElapsed >= 2.45)
                s_rpgCashDelta = 0;
        }
        // Left column vertical centering with right box:
        // Line 1: "Cash" (11px), Line 2: disc + amount (16px, EXACT same font as Time!)
        const float leftTotalH = 26.0f * scale;
        const float leftTopY = centerY - leftTotalH * 0.5f;
        const float line1Y = leftTopY;
        const float line2Y = line1Y + (10.0f * scale);

        ID3DXFont* pFontAmt = pFontDigits;
        float amtW = MeasureTextWidthCached(pFontAmt, moneyStr.c_str());
        if (amtW < 30.0f) amtW = 55.0f * scale;
        const float discSz = 13.0f * scale;
        const float discX = textEnd - amtW - (4.0f * scale) - discSz;
        const float discY = line2Y + (16.0f * scale - discSz) * 0.5f;

        // Draw circular ($) disc BEFORE Cash/amount text to keep textures grouped together!
        if (s_pRpgCashTexture)
        {
            DrawTexturedRect(pDevice, s_pRpgCashTexture, discX, discY, discSz, discSz, 0xFFFFFFFF);
        }
        else
        {
            DrawCircleSolid(pDevice, discX + discSz * 0.5f, discY + discSz * 0.5f, discSz * 0.5f, 0xFFFFFFFF, 18);
            if (s_pFontSmall)
            {
                QueueCrispText(s_pFontSmall, "$", discX, discY + 0.5f * scale,
                               discSz, discSz, D3DCOLOR_ARGB(255, 12, 12, 16), 0, DT_CENTER | DT_SINGLELINE);
            }
        }
        // Subrow 1: "Cash" label + fluid sub-pixel floating delta
        QueueCrispText(s_pFontSmall ? s_pFontSmall : s_pFontLabel, "Cash",
                       textEnd - (40.0f * scale), line1Y, 40.0f * scale, 11.0f * scale,
                       COL_TEXT_MUTED, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
        if (s_rpgCashDelta != 0 && deltaElapsed >= 0.0 && deltaElapsed < 2.45)
        {
            float alphaNorm = 1.0f;
            float offsetY = 0.0f;
            float popScale = 1.0f;
            if (deltaElapsed < 0.28)
            {
                const float u = static_cast<float>(deltaElapsed / 0.28);
                const float inv = 1.0f - u;
                const float slideEase = 1.0f - (inv * inv * inv);
                const float fadeU = std::clamp(static_cast<float>(deltaElapsed / 0.14), 0.0f, 1.0f);
                alphaNorm = sinf(fadeU * 1.5707963f);
                offsetY = (9.0f * (1.0f - slideEase) - 1.5f * slideEase) * scale;
                popScale = 0.86f + 0.14f * slideEase + sinf(u * 3.14159265f) * 0.035f * (1.0f - u);
            }
            else if (deltaElapsed < 1.85)
            {
                const float holdU = static_cast<float>((deltaElapsed - 0.28) / 1.57);
                alphaNorm = 1.0f;
                offsetY = (-1.5f - holdU * 4.5f) * scale;
                popScale = 1.0f;
            }
            else
            {
                const float outU = std::clamp(static_cast<float>((deltaElapsed - 1.85) / 0.60), 0.0f, 1.0f);
                const float outEase = outU * outU;
                alphaNorm = 1.0f - outEase;
                offsetY = (-6.0f - outEase * 8.0f) * scale;
                popScale = 1.0f - outEase * 0.06f;
            }

            const BYTE fillAlpha = static_cast<BYTE>(std::clamp(alphaNorm * 255.0f, 0.0f, 255.0f));
            const BYTE outAlpha = static_cast<BYTE>(std::clamp(alphaNorm * alphaNorm * 215.0f, 0.0f, 215.0f));
            std::string deltaStr = (s_rpgCashDelta > 0 ? "+$" : "-$") + FormatMoneyDots(std::abs(s_rpgCashDelta));
            const int fontPx = static_cast<int>(roundf(13.0f * scale));
            if (EnsureCashDeltaTexture(pDevice, deltaStr, s_rpgCashDelta > 0, fontPx, scale))
            {
                const float texW = static_cast<float>(s_cashDeltaTexW);
                const float texH = static_cast<float>(s_cashDeltaTexH);
                const float drawW = texW * popScale;
                const float drawH = texH * popScale;
                const float padScaled = 5.0f * popScale;
                const float drawX = (textEnd - (45.0f * scale) + padScaled) - drawW;
                const float centerYDelta = line1Y + ((texH - 10.0f) * 0.5f) + offsetY;
                const float drawY = centerYDelta - (drawH * 0.5f);

                DrawTexturedRect(pDevice, s_pCashDeltaTex, drawX, drawY, drawW, drawH, D3DCOLOR_ARGB(fillAlpha, 255, 255, 255));
            }
            else
            {
                DWORD deltaCol = (s_rpgCashDelta > 0)
                    ? D3DCOLOR_ARGB(fillAlpha, 74, 222, 128)
                    : D3DCOLOR_ARGB(fillAlpha, 239, 68, 68);
                DWORD outlineCol = D3DCOLOR_ARGB(outAlpha, 0, 0, 0);
                QueueCrispText(s_pFontSmall ? s_pFontSmall : s_pFontLabel, deltaStr.c_str(),
                               textEnd - (145.0f * scale), line1Y + offsetY, 100.0f * scale, 11.0f * scale,
                               deltaCol, outlineCol, DT_RIGHT | DT_SINGLELINE);
            }
        }
        // Subrow 2: Money Text (using pFontDigits!)
        QueueCrispText(pFontAmt, moneyStr.c_str(),
                       textEnd - amtW, line2Y, amtW + 4.0f, 16.0f * scale,
                       COL_TEXT_WHITE, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
        curY += rowH + rowGap;
    }
    // --- ROW 2: HEALTH & ARMOUR (MERGED OR SEPARATE) ---
    if (Config::MergeHpArmour())
    {
        const float centerY = curY + boxSize * 0.5f;
        const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
        const bool isGodHp = (pPed->m_fHealth > 1000.0f) ||
                             (pPed->bInvulnerable) ||
                             (pPed->bBulletProof && pPed->bExplosionProof && pPed->bFireProof) ||
                             (CHud::m_ItemToFlash == 4);
        const bool isGodArmour = (pPed->m_fArmour > 1000.0f) || (CHud::m_ItemToFlash == 3);
        const bool blipCycle = ((GetTickCount() / 180) % 2 == 0);
        const float hpRatio = (pPed->m_fHealth > 1000.0f) ? 1.0f : std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
        const float apRatio = (pPed->m_fArmour > 1000.0f) ? 1.0f : std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);
        const bool isLowHp = (hpRatio > 0.0f && hpRatio <= 0.15f);

        DWORD hpFillColor = COL_HEALTH_FILL;
        if ((isGodHp || isLowHp) && blipCycle) hpFillColor = D3DCOLOR_ARGB(255, 255, 255, 255);

        DWORD apFillColor = COL_ARMOUR_FILL;
        if (isGodArmour && blipCycle) apFillColor = D3DCOLOR_ARGB(255, 255, 255, 255);

        char hpPctBuf[16], apPctBuf[16];
        if (pPed->m_fHealth > 1000.0f) sprintf_s(hpPctBuf, "GOD");
        else sprintf_s(hpPctBuf, "%d%%", static_cast<int>(roundf(hpRatio * 100.0f)));

        if (pPed->m_fArmour > 1000.0f) sprintf_s(apPctBuf, "GOD");
        else sprintf_s(apPctBuf, "%d%%", static_cast<int>(roundf(apRatio * 100.0f)));

        // Box container on right
        DrawRoundedRect(pDevice, boxX, curY, boxSize, boxSize, 6.0f * scale, COL_BOX_BG);
        DrawRoundedBorder(pDevice, boxX, curY, boxSize, boxSize, 6.0f * scale, 1.0f * scale,
                          ((isGodHp || isGodArmour) && blipCycle) ? D3DCOLOR_ARGB(255, 255, 255, 255) : COL_BOX_BOR);

        // Icon inside 26x26 box: Shield when armour has more % (or equal), Heart when HP has more % (or armour == 0)
        const float iconSz = 13.0f * scale;
        const bool showShield = (pPed->m_fArmour > 0.0f) && (apRatio >= hpRatio);
        if (showShield)
        {
            if (s_pRpgShieldTexture)
            {
                DrawTexturedRect(pDevice, s_pRpgShieldTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
            }
            else
            {
                DrawVectorShield(pDevice, boxX + (boxSize - 10.0f * scale) * 0.5f, centerY - 6.0f * scale,
                                 10.0f * scale, 12.0f * scale, apFillColor, 0);
            }
        }
        else
        {
            if (s_pRpgHeartTexture)
            {
                DrawTexturedRect(pDevice, s_pRpgHeartTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
            }
            else
            {
                DrawVectorHeart(pDevice, boxX + boxSize * 0.5f, centerY - 1.0f * scale, 4.0f * scale, hpFillColor, 0);
            }
        }

        ID3DXFont* pFontLbl = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
        const bool showNumeric = Config::MinShowValues();

        const float barW = 135.0f * scale;
        const float barX = textEnd - barW;
        const float barH = 3.5f * scale;

        if (Config::GetHpArmourBarMode() == 2)
        {
            // Vertical centering, capsule rounded corners & dimensions: EXACTLY identical to "Bars: Separate (2 Rows)"
            const float leftTotalH = 17.5f * scale;
            const float leftTopY = centerY - leftTotalH * 0.5f;
            const float textY = leftTopY;
            const float barY = textY + (11.5f * scale);
            const float barH = 5.0f * scale;
            const float rad = barH * 0.5f;

            const float inset = 1.0f * scale;
            const float fillX = barX + inset;
            const float fillY = barY + 1.0f;
            const float fillW = barW - (inset * 2.0f);
            const float fillH = barH - 2.0f;
            const float fillRad = fillH * 0.5f;

            // 1. Sleek rounded capsule track (identical to default separated bar)
            DrawRoundedRect(pDevice, barX, barY, barW, barH, rad, D3DCOLOR_ARGB(190, 8, 8, 12));
            DrawRoundedBorder(pDevice, barX, barY, barW, barH, rad, 1.0f * scale, D3DCOLOR_ARGB(38, 255, 255, 255));

            if (pPed->m_fArmour > 0.0f)
            {
                // BOTH HEALTH & ARMOUR ACTIVE: 50/50 Shared Bar
                float wHpLbl = MeasureTextWidthCached(pFontLbl, "HP");
                float wHpVal = MeasureTextWidthCached(pFontLbl, hpPctBuf);

                QueueCrispText(pFontLbl, "HP", barX, textY, wHpLbl + 2.0f, 10.0f * scale,
                               COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                if (showNumeric)
                {
                    QueueCrispText(pFontLbl, hpPctBuf, barX + wHpLbl + (4.0f * scale), textY,
                                   wHpVal + 2.0f, 10.0f * scale,
                                   ((isGodHp || isLowHp) && blipCycle ? 0xFFFFFFFF : COL_TEXT_WHITE),
                                   COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                }

                float wApLbl = MeasureTextWidthCached(pFontLbl, "AP");
                float wApVal = MeasureTextWidthCached(pFontLbl, apPctBuf);

                if (showNumeric)
                {
                    QueueCrispText(pFontLbl, apPctBuf, textEnd - wApVal, textY,
                                   wApVal + 2.0f, 10.0f * scale,
                                   (isGodArmour && blipCycle ? 0xFFFFFFFF : COL_TEXT_WHITE),
                                   COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                    QueueCrispText(pFontLbl, "AP", textEnd - wApVal - (4.0f * scale) - wApLbl, textY,
                                   wApLbl + 2.0f, 10.0f * scale,
                                   COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                }
                else
                {
                    QueueCrispText(pFontLbl, "AP", textEnd - wApLbl, textY,
                                   wApLbl + 2.0f, 10.0f * scale,
                                   COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                }

                // 50/50 unified continuous fill: Health on left 50%, Armour on right 50%
                const float halfW = fillW * 0.5f;
                const float hpW = halfW * hpRatio;
                const float apW = halfW * apRatio;

                if (hpW > 0.0f)
                {
                    // Left end rounded, right end flat at seam
                    DrawHalfRoundedRect(pDevice, fillX, fillY, hpW, fillH, fillRad, true, false, hpFillColor);
                }
                if (apW > 0.0f)
                {
                    // Left end flat at seam, right end rounded if Armour reaches 100%
                    const bool roundRight = (apRatio >= 0.99f);
                    DrawHalfRoundedRect(pDevice, fillX + halfW, fillY, apW, fillH, fillRad, false, roundRight, apFillColor);
                }
            }
            else
            {
                // NO ARMOUR (0%): Health takes the entire full bar width!
                float wHpLbl = MeasureTextWidthCached(pFontLbl, "HEALTH");
                float wHpVal = MeasureTextWidthCached(pFontLbl, hpPctBuf);

                const float lblRight = showNumeric ? (textEnd - wHpVal - (6.0f * scale)) : textEnd;
                QueueCrispText(pFontLbl, "HEALTH", lblRight - wHpLbl, textY,
                               wHpLbl + 2.0f, 11.0f * scale, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                if (showNumeric)
                {
                    QueueCrispText(pFontLbl, hpPctBuf, textEnd - wHpVal, textY,
                                   wHpVal + 2.0f, 11.0f * scale,
                                   ((isGodHp || isLowHp) && blipCycle ? 0xFFFFFFFF : COL_TEXT_WHITE),
                                   COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                }

                // Full-width health fill
                if (hpRatio > 0.0f)
                {
                    const float hpFullW = fillW * hpRatio;
                    const bool roundRight = (hpRatio >= 0.99f);
                    DrawHalfRoundedRect(pDevice, fillX, fillY, hpFullW, fillH, fillRad, true, roundRight, hpFillColor);
                }
            }
        }
        else
        {
            // Line 1: Labels above bars
            const float textY = curY + 2.5f * scale;

            float wHpLbl = MeasureTextWidthCached(pFontLbl, "HP");
            float wHpVal = MeasureTextWidthCached(pFontLbl, hpPctBuf);

            QueueCrispText(pFontLbl, "HP", barX, textY, wHpLbl + 2.0f, 10.0f * scale,
                           COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
            if (showNumeric)
            {
                QueueCrispText(pFontLbl, hpPctBuf, barX + wHpLbl + (4.0f * scale), textY,
                               wHpVal + 2.0f, 10.0f * scale,
                               ((isGodHp || isLowHp) && blipCycle ? 0xFFFFFFFF : COL_TEXT_WHITE),
                               COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
            }

            float wApLbl = MeasureTextWidthCached(pFontLbl, "AP");
            float wApVal = MeasureTextWidthCached(pFontLbl, apPctBuf);

            if (showNumeric)
            {
                QueueCrispText(pFontLbl, apPctBuf, textEnd - wApVal, textY,
                               wApVal + 2.0f, 10.0f * scale,
                               (isGodArmour && blipCycle ? 0xFFFFFFFF : (pPed->m_fArmour > 0.0f ? COL_TEXT_WHITE : COL_TEXT_MUTED)),
                               COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                QueueCrispText(pFontLbl, "AP", textEnd - wApVal - (4.0f * scale) - wApLbl, textY,
                               wApLbl + 2.0f, 10.0f * scale,
                               COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
            }
            else
            {
                QueueCrispText(pFontLbl, "AP", textEnd - wApLbl, textY,
                               wApLbl + 2.0f, 10.0f * scale,
                               COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
            }

            // Top Strip: Armour (AP)
            const float barApY = textY + (11.5f * scale);
            DrawRoundedRect(pDevice, barX, barApY, barW, barH, barH * 0.5f, D3DCOLOR_ARGB(190, 8, 8, 12));
            DrawRoundedBorder(pDevice, barX, barApY, barW, barH, barH * 0.5f, 1.0f * scale, D3DCOLOR_ARGB(38, 255, 255, 255));
            if (apRatio > 0.0f)
            {
                const float inset = 0.8f * scale;
                const float fillW = (barW - (inset * 2.0f)) * apRatio;
                const float fillH = barH - (inset * 2.0f);
                DrawRoundedRect(pDevice, barX + inset, barApY + inset, fillW, fillH, fillH * 0.5f, apFillColor);
            }

            // Bottom Strip: Health (HP)
            const float barHpY = barApY + barH + (2.5f * scale);
            DrawRoundedRect(pDevice, barX, barHpY, barW, barH, barH * 0.5f, D3DCOLOR_ARGB(190, 8, 8, 12));
            DrawRoundedBorder(pDevice, barX, barHpY, barW, barH, barH * 0.5f, 1.0f * scale, D3DCOLOR_ARGB(38, 255, 255, 255));
            if (hpRatio > 0.0f)
            {
                const float inset = 0.8f * scale;
                const float fillW = (barW - (inset * 2.0f)) * hpRatio;
                const float fillH = barH - (inset * 2.0f);
                DrawRoundedRect(pDevice, barX + inset, barHpY + inset, fillW, fillH, fillH * 0.5f, hpFillColor);
            }
        }

        curY += rowH + rowGap;
    }
    else
    {
        const float centerY = curY + boxSize * 0.5f;
        const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
        const bool isGodHp = (pPed->m_fHealth > 1000.0f) ||
                             (pPed->bInvulnerable) ||
                             (pPed->bBulletProof && pPed->bExplosionProof && pPed->bFireProof) ||
                             (CHud::m_ItemToFlash == 4);
        const bool blipCycle = ((GetTickCount() / 180) % 2 == 0);
        const float hpRatio = (pPed->m_fHealth > 1000.0f) ? 1.0f : std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
        const bool isLowHp = (hpRatio > 0.0f && hpRatio <= 0.15f);
        DWORD hpFillColor = COL_HEALTH_FILL;
        if ((isGodHp || isLowHp) && blipCycle)
        {
            hpFillColor = D3DCOLOR_ARGB(255, 255, 255, 255);
        }
        char hpPctBuf[16];
        if (pPed->m_fHealth > 1000.0f)
        {
            sprintf_s(hpPctBuf, "GOD");
        }
        else
        {
            const int hpPct = static_cast<int>(roundf(hpRatio * 100.0f));
            sprintf_s(hpPctBuf, "%d%%", hpPct);
        }
        ID3DXFont* pFontLbl = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
        float wHpLbl = MeasureTextWidthCached(pFontLbl, "HEALTH");
        float wHpVal = MeasureTextWidthCached(pFontLbl, hpPctBuf);
        const float leftTotalH = 17.5f * scale;
        const float leftTopY = centerY - leftTotalH * 0.5f;
        const float textY = leftTopY;
        const float barY = textY + (11.5f * scale);
        const bool showNumeric = Config::MinShowValues();
        const float lblRight = showNumeric ? (textEnd - wHpVal - (6.0f * scale)) : textEnd;

        DrawRoundedRect(pDevice, boxX, curY, boxSize, boxSize, 6.0f * scale, COL_BOX_BG);
        DrawRoundedBorder(pDevice, boxX, curY, boxSize, boxSize, 6.0f * scale, 1.0f * scale,
                          (isGodHp && blipCycle) ? D3DCOLOR_ARGB(255, 255, 255, 255) : COL_BOX_BOR);
        // Subrow 2: Sleek 135x5px rounded capsule bar (drawn before text to share primitive state pass)
        const float barW = 135.0f * scale;
        const float barH = 5.0f * scale;
        const float barX = textEnd - barW;
        DrawRoundedRect(pDevice, barX, barY, barW, barH, barH * 0.5f, D3DCOLOR_ARGB(190, 8, 8, 12));
        DrawRoundedBorder(pDevice, barX, barY, barW, barH, barH * 0.5f, 1.0f * scale, D3DCOLOR_ARGB(38, 255, 255, 255));
        if (hpRatio > 0.0f)
        {
            const float inset = 1.0f * scale;
            const float fillW = (barW - (inset * 2.0f)) * hpRatio;
            const float fillY = barY + 1.0f;
            const float fillH = barH - 2.0f;
            DrawRoundedRect(pDevice, barX + inset, fillY, fillW, fillH, fillH * 0.5f, hpFillColor);
        }
        // Icon inside 26x26 box: compact 13x13 red SVG heart centered at centerY
        const float iconSz = 13.0f * scale;
        if (s_pRpgHeartTexture)
        {
            DrawTexturedRect(pDevice, s_pRpgHeartTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
        }
        else
        {
            DrawVectorHeart(pDevice, boxX + boxSize * 0.5f, centerY - 1.0f * scale, 4.0f * scale, hpFillColor, 0);
        }
        QueueCrispText(pFontLbl, "HEALTH", lblRight - wHpLbl, textY,
                       wHpLbl + 2.0f, 11.0f * scale, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        if (showNumeric)
        {
            QueueCrispText(pFontLbl, hpPctBuf, textEnd - wHpVal, textY,
                           wHpVal + 2.0f, 11.0f * scale, ((isGodHp || isLowHp) && blipCycle ? 0xFFFFFFFF : COL_TEXT_WHITE), COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        }
        curY += rowH + rowGap;
    }
    // --- ROW 3: ARMOUR BAR + SHIELD BOX ---
    if (!Config::MergeHpArmour() && Config::MinShowArmour() && pPed->m_fArmour > 0.0f)
    {
        const float centerY = curY + boxSize * 0.5f;
        const bool isGodArmour = (pPed->m_fArmour > 1000.0f) || (CHud::m_ItemToFlash == 3);
        const bool blipCycle = ((GetTickCount() / 180) % 2 == 0);
        const float apRatio = (pPed->m_fArmour > 1000.0f) ? 1.0f : std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);
        DWORD apFillColor = COL_ARMOUR_FILL;
        if (isGodArmour && blipCycle)
        {
            apFillColor = D3DCOLOR_ARGB(255, 255, 255, 255);
        }
        char apPctBuf[16];
        if (pPed->m_fArmour > 1000.0f)
        {
            sprintf_s(apPctBuf, "GOD");
        }
        else
        {
            const int apPct = static_cast<int>(roundf(apRatio * 100.0f));
            sprintf_s(apPctBuf, "%d%%", apPct);
        }
        ID3DXFont* pFontLbl = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
        float wApLbl = MeasureTextWidthCached(pFontLbl, "ARMOUR");
        float wApVal = MeasureTextWidthCached(pFontLbl, apPctBuf);
        const float leftTotalH = 17.5f * scale;
        const float leftTopY = centerY - leftTotalH * 0.5f;
        const float textY = leftTopY;
        const float barY = textY + (11.5f * scale);
        const bool showNumericAp = Config::MinShowValues();
        const float lblApRight = showNumericAp ? (textEnd - wApVal - (6.0f * scale)) : textEnd;

        DrawRoundedRect(pDevice, boxX, curY, boxSize, boxSize, 6.0f * scale, COL_BOX_BG);
        DrawRoundedBorder(pDevice, boxX, curY, boxSize, boxSize, 6.0f * scale, 1.0f * scale,
                          (isGodArmour && blipCycle) ? D3DCOLOR_ARGB(255, 255, 255, 255) : COL_BOX_BOR);
        const float barW = 135.0f * scale;
        const float barH = 5.0f * scale;
        const float barX = textEnd - barW;
        DrawRoundedRect(pDevice, barX, barY, barW, barH, barH * 0.5f, D3DCOLOR_ARGB(190, 8, 8, 12));
        DrawRoundedBorder(pDevice, barX, barY, barW, barH, barH * 0.5f, 1.0f * scale, D3DCOLOR_ARGB(38, 255, 255, 255));
        if (apRatio > 0.0f)
        {
            const float inset = 1.0f * scale;
            const float fillW = (barW - (inset * 2.0f)) * apRatio;
            const float fillY = barY + 1.0f;
            const float fillH = barH - 2.0f;
            DrawRoundedRect(pDevice, barX + inset, fillY, fillW, fillH, fillH * 0.5f, apFillColor);
        }
        // Icon inside 26x26 box: compact 13x13 silver SVG shield centered at centerY
        const float iconSz = 13.0f * scale;
        if (s_pRpgShieldTexture)
        {
            DrawTexturedRect(pDevice, s_pRpgShieldTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
        }
        else
        {
            DrawVectorShield(pDevice, boxX + (boxSize - 10.0f * scale) * 0.5f, centerY - 6.0f * scale,
                             10.0f * scale, 12.0f * scale, apFillColor, 0);
        }
        QueueCrispText(pFontLbl, "ARMOUR", lblApRight - wApLbl, textY,
                       wApLbl + 2.0f, 11.0f * scale, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        if (showNumericAp)
        {
            QueueCrispText(pFontLbl, apPctBuf, textEnd - wApVal, textY,
                           wApVal + 2.0f, 11.0f * scale, (isGodArmour && blipCycle ? 0xFFFFFFFF : COL_TEXT_WHITE), COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        }
        curY += rowH + rowGap;
    }
    // --- ROW 3b: OXYGEN / BREATH BAR (ONLY VISIBLE WHEN SUBMERGED) ---
    static DWORD s_rpgLastSubmergedTick = 0;
    const bool isSubmerged = IsPlayerPedSubmerged(pPed);
    const DWORD rpgNowTick = GetTickCount();
    if (isSubmerged)
    {
        s_rpgLastSubmergedTick = rpgNowTick;
    }
    float breathRatio = 1.0f;
    int breathPct = 100;
    bool shouldShowBreath = false;
    if (Config::ShowBreath() && (isSubmerged || (rpgNowTick - s_rpgLastSubmergedTick) < 2500))
    {
        const float maxBreath = GetPlayerMaxBreath();
        const float rawBreath = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fBreath : maxBreath;
        breathRatio = std::clamp(rawBreath / maxBreath, 0.0f, 1.0f);
        breathPct = static_cast<int>(roundf(breathRatio * 100.0f));
        shouldShowBreath = isSubmerged || (breathRatio < 0.99f);
    }
    if (shouldShowBreath)
    {
        const float centerY = curY + boxSize * 0.5f;
        DrawRowBox(curY);
        constexpr DWORD COL_BREATH_FILL = D3DCOLOR_ARGB(255, 56, 189, 248); // Vibrant Sky Cyan (#38bdf8)
        DWORD breathColor = COL_BREATH_FILL;
        if (breathRatio <= 0.20f && ((GetTickCount() / 250) % 2 == 0))
        {
            breathColor = D3DCOLOR_ARGB(255, 239, 68, 68); // Low oxygen warning pulse
        }
        char oxyPctBuf[16];
        sprintf_s(oxyPctBuf, "%d%%", breathPct);
        ID3DXFont* pFontLbl = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
        float wOxyLbl = MeasureTextWidthCached(pFontLbl, "OXYGEN");
        float wOxyVal = MeasureTextWidthCached(pFontLbl, oxyPctBuf);
        const float leftTotalH = 17.5f * scale;
        const float leftTopY = centerY - leftTotalH * 0.5f;
        const float textY = leftTopY;
        const float barY = textY + (11.5f * scale);
        const bool showNumericOxy = Config::MinShowValues();
        const float lblOxyRight = showNumericOxy ? (textEnd - wOxyVal - (6.0f * scale)) : textEnd;

        const float barW = 135.0f * scale;
        const float barH = 5.0f * scale;
        const float barX = textEnd - barW;
        DrawRoundedRect(pDevice, barX, barY, barW, barH, barH * 0.5f, D3DCOLOR_ARGB(190, 8, 8, 12));
        DrawRoundedBorder(pDevice, barX, barY, barW, barH, barH * 0.5f, 1.0f * scale, D3DCOLOR_ARGB(38, 255, 255, 255));
        if (breathRatio > 0.0f)
        {
            const float inset = 1.0f * scale;
            const float fillW = (barW - (inset * 2.0f)) * breathRatio;
            const float fillY = barY + 1.0f;
            const float fillH = barH - 2.0f;
            DrawRoundedRect(pDevice, barX + inset, fillY, fillW, fillH, fillH * 0.5f, breathColor);
        }
        // Icon inside 26x26 box: compact 13x13 cyan lungs icon centered at centerY
        const float iconSz = 13.0f * scale;
        if (s_pRpgOxygenTexture)
        {
            DrawTexturedRect(pDevice, s_pRpgOxygenTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
        }
        else
        {
            DrawVectorOxygen(pDevice, boxX + boxSize * 0.5f, centerY, 5.0f * scale, breathColor, 0);
        }
        QueueCrispText(pFontLbl, "OXYGEN", lblOxyRight - wOxyLbl, textY,
                       wOxyLbl + 2.0f, 11.0f * scale, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        if (showNumericOxy)
        {
            QueueCrispText(pFontLbl, oxyPctBuf, textEnd - wOxyVal, textY,
                           wOxyVal + 2.0f, 11.0f * scale, (breathRatio <= 0.20f ? breathColor : COL_TEXT_WHITE), COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
        }
        curY += rowH + rowGap;
    }
    // --- ROW 4: WEAPON & AMMO (ONLY APPEARS WHEN GUN / WEAPON EQUIPPED, NOT UNARMED FIST!) ---
    if (Config::MinShowAmmo() && weaponType > 0)
    {
        const float centerY = curY + boxSize * 0.5f;
        DrawRowBox(curY);
        // Weapon icon inside 26x26 box, centered (reuse pActiveIcon already loaded in Header)
        if (pActiveIcon)
        {
            const float maxIconW = 18.0f * scale;
            const float maxIconH = 13.0f * scale;
            float drawW = maxIconW;
            float drawH = maxIconH;
            UINT wTexW = 0, wTexH = 0;
            if (weaponType > 0 && GetTextureDimensionsCached(pActiveIcon, wTexW, wTexH))
            {
                float aspect = static_cast<float>(wTexW) / static_cast<float>(wTexH);
                if (aspect > (maxIconW / maxIconH))
                {
                    drawW = maxIconW;
                    drawH = maxIconW / aspect;
                }
                else
                {
                    drawH = maxIconH;
                    drawW = maxIconH * aspect;
                }
            }
            const float iconCx = boxX + boxSize * 0.5f;
            DrawTexturedRect(pDevice, pActiveIcon, iconCx - drawW * 0.5f, centerY - drawH * 0.5f, drawW, drawH, 0xFFFFFFFF);
        }
        // Left column: Weapon name (11px) + ammo (16px) tight together (10px gap). Midpoint = centerY!
        const float leftTotalH = 26.0f * scale;
        const float leftTopY = centerY - leftTotalH * 0.5f;
        const float line1Y = leftTopY;
        const float line2Y = line1Y + (10.0f * scale);
        const char* wpName = GetWeaponDisplayName(weaponType);
        QueueCrispText(s_pFontSmall ? s_pFontSmall : s_pFontLabel, wpName,
                       textEnd - (180.0f * scale), line1Y, 180.0f * scale, 11.0f * scale,
                       COL_TEXT_MUTED, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
        if (totalAmmo > 0)
        {
            if (clipAmmo > 0 && totalAmmo > clipAmmo)
            {
                char clipBuf[16], resBuf[16];
                sprintf_s(clipBuf, "%u", clipAmmo);
                sprintf_s(resBuf, "%u", totalAmmo - clipAmmo);
                ID3DXFont* pFontClip = pFontDigits;
                ID3DXFont* pFontRes  = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
                float wClip  = MeasureTextWidthCached(pFontClip, clipBuf);
                float wSlash = MeasureTextWidthCached(pFontRes, " / ");
                float wRes   = MeasureTextWidthCached(pFontRes, resBuf);
                float curAmmoX = textEnd - (wClip + wSlash + wRes);
                QueueCrispText(pFontClip, clipBuf, curAmmoX, line2Y, wClip + 2.0f, 16.0f * scale, COL_TEXT_WHITE, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                curAmmoX += wClip;
                QueueCrispText(pFontRes, " / ", curAmmoX, line2Y + 2.0f * scale, wSlash + 2.0f, 13.0f * scale, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
                curAmmoX += wSlash;
                QueueCrispText(pFontRes, resBuf, curAmmoX, line2Y + 2.0f * scale, wRes + 2.0f, 13.0f * scale, COL_TEXT_MUTED, COL_OUTLINE, DT_LEFT | DT_SINGLELINE);
            }
            else
            {
                char ammoBuf[32];
                sprintf_s(ammoBuf, "%u", totalAmmo);
                QueueCrispText(pFontDigits, ammoBuf,
                               textEnd - (80.0f * scale), line2Y, 80.0f * scale, 16.0f * scale,
                               COL_TEXT_WHITE, COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
            }
        }
        curY += rowH + rowGap;
    }
    // --- ROW 5: WANTED LEVEL ---
    if (Config::ShowStars())
    {
        int wanted = GetPlayerWantedLevelSafe(pPed);
        if (wanted > 0)
        {
            const float centerY = curY + boxSize * 0.5f;
            DrawRowBox(curY);
            // Icon inside 26x26 box: compact 13x13 gold SVG star centered at centerY
            const float iconSz = 13.0f * scale;
            if (s_pRpgStarTexture)
            {
                DrawTexturedRect(pDevice, s_pRpgStarTexture, boxX + (boxSize - iconSz) * 0.5f, centerY - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
            }
            else
            {
                DrawVectorStar(pDevice, boxX + boxSize * 0.5f, centerY, 4.5f * scale, D3DCOLOR_ARGB(255, 245, 158, 11), 0);
            }
            // Left column: "Wanted Level" (11px) + stars (12px) tight together (10px gap). Midpoint = centerY!
            const float leftTotalH = 24.0f * scale;
            const float leftTopY = centerY - leftTotalH * 0.5f;
            const float line1Y = leftTopY;
            const float line2Y = line1Y + (10.0f * scale);
            QueueCrispText(s_pFontSmall ? s_pFontSmall : s_pFontLabel, "Wanted Level",
                           textEnd - (120.0f * scale), line1Y, 120.0f * scale, 11.0f * scale,
                           D3DCOLOR_ARGB(255, 251, 191, 36), COL_OUTLINE, DT_RIGHT | DT_SINGLELINE);
            const float starSz  = 11.0f * scale;
            const float starGap = 3.0f * scale;
            const float totalStarsW = static_cast<float>(wanted) * starSz + static_cast<float>(wanted - 1) * starGap;
            const float startStarX = textEnd - totalStarsW;
            for (int s = 0; s < wanted; ++s)
            {
                float sx = startStarX + s * (starSz + starGap);
                if (s_pRpgStarTexture)
                {
                    DrawTexturedRect(pDevice, s_pRpgStarTexture, sx, line2Y + (12.0f * scale - starSz) * 0.5f, starSz, starSz, 0xFFFFFFFF);
                }
                else
                {
                    DrawVectorStar(pDevice, sx + starSz * 0.5f, line2Y + 6.0f * scale, starSz * 0.45f,
                                   D3DCOLOR_ARGB(255, 245, 158, 11), 0);
                }
            }
            curY += rowH + rowGap;
        }
    }
    for (int i = 0; i < deferredCount; ++i)
    {
        const DeferredRpgText& d = deferredTexts[i];
        DrawTextWithCrispOutline(d.font, d.text, d.x, d.y, d.w, d.h, d.color, d.outlineColor, d.format);
    }
    RenderAdminReportsBadge(pDevice, rightEdge, curY, scale);
}

void CardHud::RenderEssentialHud(IDirect3DDevice9* dev, CPlayerPed* ped, float k, float screenW)
{
    for (auto f : essentialFonts) if (!f) return;
    EnsureRpgTextures(dev);
    constexpr DWORD white=0xffffffff, grey=0xffa5abb4;
    const float right=roundf(screenW-(Config::GetOffsetX()+18)*k);
    const float top=roundf(Config::GetOffsetY()*k);
    const float left=right-354*k;
    auto width=[](int f,const char* str){ return MeasureTextWidthCached(essentialFonts[f],str); };
    // Place runs from right to left so changing counters never shift the right edge.
    auto run=[&](int f,const char* str,float x,float cy,DWORD color=0xffffffff){
        float w=width(f,str);
        DrawTextCached(4,essentialFonts[f],str,roundf(x-w),roundf(cy-26*k),w+3,52*k,
                            color,0,DT_LEFT|DT_VCENTER|DT_SINGLELINE,0.f);
        return x-w;
    };
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char time[24],date[20],seconds[8];
    sprintf_s(time,"%02d:%02d",now.wHour,now.wMinute);
    sprintf_s(seconds,"%02d",now.wSecond);
    sprintf_s(date,"%02d.%02d.%04d",now.wDay,now.wMonth,now.wYear);
    if(!s_liveClockTime.empty()) sprintf_s(time,"%.5s",s_liveClockTime.c_str());
    if(!s_liveClockDate.empty()) sprintf_s(date,"%.16s",s_liveClockDate.c_str());
    if(Config::ShowClockSeconds())
        sprintf_s(time+5,sizeof(time)-5,":%.2s",s_liveClockSeconds.empty()?seconds:s_liveClockSeconds.c_str());

    std::string host=Config::IsAutoServerName()?SampUtils::GetServerHostName():Config::GetServerName();
    if(host.empty()) host="SA-MP";
    const float limit=354*k-width(5,date)-18*k;
    if(width(4,host.c_str())>limit){
        auto split=host.find(" - ");
        if(split!=std::string::npos) host.resize(split);
        if(width(4,host.c_str())>limit){
            size_t lo=0,hi=host.size();
            while(lo+1<hi){
                size_t mid=(lo+hi)/2;
                if(width(4,(host.substr(0,mid)+"...").c_str())<=limit) lo=mid; else hi=mid;
            }
            host.resize(lo);
            host+="...";
        }
    }

    const bool armor=ped->m_fArmour>0;
    const bool oxygen=ped->m_pPlayerData && IsPlayerPedSubmerged(ped);
    const int wanted=GetPlayerWantedLevelSafe(ped);
    const float footerY=top+(213+35*int(armor)+35*int(oxygen)+36*int(wanted>0))*k;
    const float footerW=std::min(390*k,width(5,date)+18*k+width(4,host.c_str())+36*k);
    Setup2DPrimitiveStates(dev);
    ChatSurface::panel(dev,left-18*k,top,390*k,footerY-top+36*k,44*k,36*k,12*k,1,1,footerW,true);

    char buf[48];
    float x=run(3,ModuriNav::Romanian()?" / 1000 jucatori":" / 1000 players",right,top+22*k,grey);
    sprintf_s(buf,"%d",SampUtils::GetOnlinePlayersCount());
    x=run(2,buf,x,top+22*k);
    sprintf_s(buf,"%d",SampUtils::GetLocalPlayerId());
    x=run(2,buf,left+width(3,"ID")+6*k+width(2,buf),top+22*k);
    run(3,"ID",x-6*k,top+22*k,grey);

    const float column=right-114*k;
    const int clockFont=width(0,time)>(Config::ShowWeatherRpg()?194.f:240.f)*k?1:0;
    x=run(clockFont,time,column,top+84*k);
    if(Config::ShowWeatherRpg())
        if(auto weather=GetCurrentWeatherTexture(dev,atoi(time)))
            DrawTexturedRect(dev,weather,x-40*k,top+69*k,30*k,30*k,white);
    auto info=ped->GetPlayerInfoForThisPlayerPed();
    const int balance=info?info->m_nMoney:CWorld::Players[0].m_nMoney;
    static int lastBalance=0;
    static std::string cash;
    if(cash.empty() || balance!=lastBalance){
        cash=FormatMoneyDots(balance);
        lastBalance=balance;
    }
    const int cashFont=width(1,cash.c_str())>206*k?2:1;
    x=run(cashFont,cash.c_str(),column,top+136*k);
    run(cashFont,"$",x-9*k,top+136*k,0xff4ade80);

    auto weapon=ped->GetWeapon();
    int type=weapon?int(weapon->m_eWeaponType):0;
    const bool ammo=type>=16 && type<=43 && type!=40 && weapon->m_nAmmoTotal>0;
    auto icon=type>0?GetWeaponTexture(dev,ped):
        (Config::GetFistStyle()==0 && s_pRpgFistCleanTexture?s_pRpgFistCleanTexture:GetFistTexture(dev));
    DrawRoundedRect(dev,right-96*k,top+60*k,96*k,96*k,8*k,0xeb141519);
    const float cx=right-48*k,cy=top+(ammo?97:108)*k;
    if(icon){
        float w=58*k,h=w;
        UINT tw=0,th=0;
        if(GetTextureDimensionsCached(icon,tw,th) && tw && th){
            if(tw>th) h*=float(th)/tw; else w*=float(tw)/th;
        }
        DrawTexturedRect(dev,icon,cx-w/2,cy-h/2,w,h,white);
    }else{
        const char* name=GetWeaponDisplayName(type);
        if(name && width(5,name)<96*k) run(5,name,cx+width(5,name)/2,cy);
    }
    if(ammo){
        unsigned total=weapon->m_nAmmoTotal,clip=std::min(total,unsigned(weapon->m_nAmmoInClip));
        if(type>=22 && type<=34) sprintf_s(buf,"%u / %u",clip,total-clip);
        else sprintf_s(buf,"%u",total);
        if(width(4,buf)>96*k) sprintf_s(buf,"%u",total);
        run(4,buf,cx+width(4,buf)/2,top+138*k);
    }

    float y=top+182*k;
    auto bar=[&](const char* label,float ratio,DWORD color){
        ratio=std::clamp(ratio,0.f,1.f);
        float bx=left+48*k,by=roundf(y-5*k),bw=252*k;
        DrawRoundedRect(dev,bx,by,bw,10*k,5*k,0x1affffff);
        if(ratio>0) DrawRoundedRect(dev,bx,by,bw*ratio,10*k,5*k,color);
        run(5,label,left+width(5,label),y,grey);
        sprintf_s(buf,"%d",int(roundf(100*ratio)));
        run(4,buf,right,y);
        y+=35*k;
    };
    bar("HP",ped->m_fHealth/(ped->m_fMaxHealth>0?ped->m_fMaxHealth:100.f),0xffff505e);
    if(armor) bar("AR",ped->m_fArmour/100.f,0xffe8e9ec);
    if(oxygen)
        bar("O2",ped->m_pPlayerData->m_fBreath/std::max(1.f,GetPlayerMaxBreath()),0xff38bdf8);
    if(wanted>0){
        for(int i=0;i<6;++i)
            DrawVectorStar(dev,right-(12+28*(5-i))*k,y,12*k,i<wanted?0xffffc247:0xff4a4e55,0);
    }
    x=run(4,host.c_str(),right,footerY+18*k);
    run(5,date,x-18*k,footerY+18*k,grey);
    RenderAdminReportsBadge(dev,right+18*k,footerY+44*k,k);
}

void CardHud::RenderDigitalBoldHud(IDirect3DDevice9* pDevice, CPlayerPed* pPed, float scale, float screenW)
{
    // Style 4: RPG 2 ("HUD 9 — matches Digital Bold speedo")
    // Supersampled AA dark-glass circle & 60x46 tiles + 24 pixel-snapped bars + soft CSS shadows
    EnsureRpgTextures(pDevice);
    EnsureBoldHudTextures(pDevice);

    const float S = 0.92f * scale;
    const float rightEdge = screenW - (Config::GetOffsetX() * scale);
    const float topY = Config::GetOffsetY() * scale;

    constexpr DWORD COL_WHITE     = D3DCOLOR_ARGB(255, 255, 255, 255);
    constexpr DWORD COL_DIM       = D3DCOLOR_ARGB(180, 255, 255, 255); // sleek translucent white
    constexpr DWORD COL_BOX_BG    = D3DCOLOR_ARGB(72, 0, 0, 0);        // fallback fill
    constexpr DWORD COL_BOX_BOR   = D3DCOLOR_ARGB(36, 255, 255, 255);  // fallback border
    constexpr DWORD COL_AV_BOR    = D3DCOLOR_ARGB(64, 255, 255, 255);
    constexpr DWORD COL_SEG_OFF   = D3DCOLOR_ARGB(62, 255, 255, 255);  // rgba(255,255,255,.24)
    constexpr DWORD COL_SEG_SH    = D3DCOLOR_ARGB(48, 0, 0, 0);        // subtle lit segment shadow
    constexpr DWORD COL_HP_NORMAL = D3DCOLOR_ARGB(255, 255, 90, 77);   // #ff5a4d
    constexpr DWORD COL_HP_LOW    = D3DCOLOR_ARGB(255, 255, 59, 48);   // #ff3b30
    constexpr DWORD COL_AP_FILL   = D3DCOLOR_ARGB(255, 226, 232, 240); // #e2e8f0
    constexpr DWORD COL_OXY_FILL  = D3DCOLOR_ARGB(255, 56, 189, 248);  // #38bdf8
    constexpr BYTE  SH_PRIMARY    = 148;
    constexpr BYTE  SH_MUTED      = 78;

    const float boxW = 60.0f * S;
    const float boxH = 46.0f * S;
    const float boxRx = 10.0f * S;
    const float boxX = rightEdge - boxW;
    const float R = boxX - 14.0f * S; // right edge of left-hand content column (HTML R=258 vs boxX=272)
    const float rowGap = 10.0f * S;

    CWeapon* pWeapon = pPed->GetWeapon();
    const int weaponType = pWeapon ? static_cast<int>(pWeapon->m_eWeaponType) : 0;
    const unsigned int clipAmmo = pWeapon ? pWeapon->m_nAmmoInClip : 0;
    const unsigned int totalAmmo = pWeapon ? pWeapon->m_nAmmoTotal : 0;

    // Live server date & clock (same logic as RenderRpgHud)
    char tb[16], sb[8], db[16];
    const char* liveTime = nullptr;
    const char* liveSeconds = nullptr;
    const char* liveDate = nullptr;
    SYSTEMTIME st = {};
    bool haveLocal = false;
    auto getLt = [&]() -> const SYSTEMTIME& {
        if (!haveLocal) { GetLocalTime(&st); haveLocal = true; }
        return st;
    };
    if (!s_liveClockTime.empty()) liveTime = s_liveClockTime.c_str();
    else { sprintf_s(tb, "%02d:%02d", getLt().wHour, getLt().wMinute); liveTime = tb; }
    if (!s_liveClockSeconds.empty()) liveSeconds = s_liveClockSeconds.c_str();
    else { sprintf_s(sb, "%02d", getLt().wSecond); liveSeconds = sb; }
    if (!s_liveClockDate.empty()) liveDate = s_liveClockDate.c_str();
    else { sprintf_s(db, "%02d.%02d.%04d", getLt().wDay, getLt().wMonth, getLt().wYear); liveDate = db; }

    ID3DXFont* fTime  = s_pFontBoldTime  ? s_pFontBoldTime  : s_pFontMetaVal;
    ID3DXFont* fCash  = s_pFontBoldCash  ? s_pFontBoldCash  : s_pFontMetaVal;
    ID3DXFont* fHp    = s_pFontBoldHp    ? s_pFontBoldHp    : s_pFontLabel;
    ID3DXFont* fInfo  = s_pFontBoldInfo  ? s_pFontBoldInfo  : s_pFontSmall;
    ID3DXFont* fMicro = s_pFontBoldMicro ? s_pFontBoldMicro : s_pFontSmall;

    struct BoldTextCmd { ID3DXFont* font; char text[64]; float x, y, w, h; DWORD col, fmt; BYTE shA; };
    BoldTextCmd textCmds[40];
    int textCount = 0;
    auto queueText = [&](ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD col, DWORD fmt, BYTE shA) {
        if (!f || !txt || !txt[0] || textCount >= 40) return;
        BoldTextCmd& c = textCmds[textCount++];
        c.font = f;
        strcpy_s(c.text, txt);
        c.x = x; c.y = y; c.w = w; c.h = h;
        c.col = col; c.fmt = fmt; c.shA = shA;
    };

    // Batched triangle buffer for all 24-segment bars (drawn in 1 call)
    static std::vector<HudVertex2D> s_segVerts;
    s_segVerts.clear();
    s_segVerts.reserve(700);
    auto pushSegQuad = [&](float qx, float qy, float qw, float qh, DWORD col) {
        s_segVerts.push_back({ qx,      qy,      0.0f, 1.0f, col });
        s_segVerts.push_back({ qx + qw, qy,      0.0f, 1.0f, col });
        s_segVerts.push_back({ qx,      qy + qh, 0.0f, 1.0f, col });
        s_segVerts.push_back({ qx + qw, qy,      0.0f, 1.0f, col });
        s_segVerts.push_back({ qx + qw, qy + qh, 0.0f, 1.0f, col });
        s_segVerts.push_back({ qx,      qy + qh, 0.0f, 1.0f, col });
    };

    auto drawGlassBox = [&](float y, bool flashBorder = false) {
        if (s_pBoldGlassBoxTex)
        {
            const float pad = 8.0f * S;
            DrawTexturedRect(pDevice, s_pBoldGlassBoxTex, boxX - pad, y - pad, boxW + pad * 2.0f, boxH + pad * 2.0f, 0xFFFFFFFF);
            if (flashBorder)
                DrawRoundedBorder(pDevice, boxX, y, boxW, boxH, boxRx, (std::max)(1.0f, 1.0f * S), COL_WHITE);
        }
        else
        {
            DrawRoundedRect(pDevice, boxX, y, boxW, boxH, boxRx, COL_BOX_BG);
            DrawRoundedBorder(pDevice, boxX, y, boxW, boxH, boxRx, (std::max)(1.0f, 1.0f * S), flashBorder ? COL_WHITE : COL_BOX_BOR);
        }
    };

    // Shared 24-segment geometry (pixel-snapped so every segment is identical across all rows & modes)
    constexpr int SEG_N = 24;
    const float segW    = (std::max)(2.0f, roundf(5.5f * S));
    const float segGap  = (std::max)(1.0f, roundf(3.0f * S));
    const float segStep = segW + segGap;
    const float barStartX = floorf(R + 0.5f) - static_cast<float>(SEG_N - 1) * segStep - segW;

    auto drawGlowSpan = [&](float xStart, float litW, float by, float sh) {
        if (litW <= 0.0f || !s_pBoldSoftGlowTex) return;
        const float capW = 9.5f * S;
        const float padY = (std::min)(8.5f * S, sh * 0.75f);
        const float x0 = xStart - capW;
        const float x1 = xStart;
        const float x2 = xStart + litW;
        const float x3 = x2 + capW;
        const float y0 = by - padY + 1.8f * S;
        const float y1 = by + sh + padY + 1.8f * S;
        const DWORD gCol = D3DCOLOR_ARGB(72, 255, 255, 255);
        const HudTexVert v[18] = {
            { x0, y0, 0.0f, 1.0f, gCol, 0.0f, 0.0f }, { x1, y0, 0.0f, 1.0f, gCol, 0.5f, 0.0f }, { x0, y1, 0.0f, 1.0f, gCol, 0.0f, 1.0f },
            { x1, y0, 0.0f, 1.0f, gCol, 0.5f, 0.0f }, { x1, y1, 0.0f, 1.0f, gCol, 0.5f, 1.0f }, { x0, y1, 0.0f, 1.0f, gCol, 0.0f, 1.0f },
            { x1, y0, 0.0f, 1.0f, gCol, 0.5f, 0.0f }, { x2, y0, 0.0f, 1.0f, gCol, 0.5f, 0.0f }, { x1, y1, 0.0f, 1.0f, gCol, 0.5f, 1.0f },
            { x2, y0, 0.0f, 1.0f, gCol, 0.5f, 0.0f }, { x2, y1, 0.0f, 1.0f, gCol, 0.5f, 1.0f }, { x1, y1, 0.0f, 1.0f, gCol, 0.5f, 1.0f },
            { x2, y0, 0.0f, 1.0f, gCol, 0.5f, 0.0f }, { x3, y0, 0.0f, 1.0f, gCol, 1.0f, 0.0f }, { x2, y1, 0.0f, 1.0f, gCol, 0.5f, 1.0f },
            { x3, y0, 0.0f, 1.0f, gCol, 1.0f, 0.0f }, { x3, y1, 0.0f, 1.0f, gCol, 1.0f, 1.0f }, { x2, y1, 0.0f, 1.0f, gCol, 0.5f, 1.0f },
        };
        if (s_textBatchActive) FlushTextBatch();
        EnsureTexRectStates(pDevice);
        pDevice->SetTexture(0, s_pBoldSoftGlowTex);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 6, v, sizeof(HudTexVert));
        s_primitiveStatesDirty = true;
    };

    auto drawSegmentedBar = [&](float barY, float ratio, DWORD activeCol, float heightScale = 13.5f) {
        const int lit = static_cast<int>(roundf(std::clamp(ratio, 0.0f, 1.0f) * static_cast<float>(SEG_N)));
        const float sh   = (std::max)(4.0f, roundf(heightScale * S));
        const float by   = floorf(barY + 0.5f);
        const float shDy = (std::max)(1.0f, roundf(1.2f * S));
        if (lit > 0)
            drawGlowSpan(barStartX, static_cast<float>(lit - 1) * segStep + segW, by, sh);
        for (int i = 0; i < SEG_N; ++i)
        {
            const float bx = barStartX + static_cast<float>(i) * segStep;
            if (i < lit)
                pushSegQuad(bx, by + shDy, segW, sh, COL_SEG_SH);
            pushSegQuad(bx, by, segW, sh, (i < lit) ? activeCol : COL_SEG_OFF);
        }
    };

    auto drawSplitSegmentedBar = [&](float barY, float leftRatio, DWORD leftCol, float rightRatio, DWORD rightCol) {
        constexpr int HALF_N = SEG_N / 2; // 12 left (HP) + 12 right (AP)
        const int leftLit  = static_cast<int>(roundf(std::clamp(leftRatio, 0.0f, 1.0f) * static_cast<float>(HALF_N)));
        const int rightLit = static_cast<int>(roundf(std::clamp(rightRatio, 0.0f, 1.0f) * static_cast<float>(HALF_N)));
        const float sh   = (std::max)(5.0f, roundf(13.5f * S));
        const float by   = floorf(barY + 0.5f);
        const float shDy = (std::max)(1.0f, roundf(1.2f * S));
        if (leftLit > 0)
            drawGlowSpan(barStartX, static_cast<float>(leftLit - 1) * segStep + segW, by, sh);
        if (rightLit > 0)
            drawGlowSpan(barStartX + static_cast<float>(HALF_N) * segStep, static_cast<float>(rightLit - 1) * segStep + segW, by, sh);
        for (int i = 0; i < SEG_N; ++i)
        {
            const float bx = barStartX + static_cast<float>(i) * segStep;
            const bool isLit = (i < HALF_N) ? (i < leftLit) : ((i - HALF_N) < rightLit);
            const DWORD col  = (i < HALF_N) ? leftCol : rightCol;
            if (isLit)
                pushSegQuad(bx, by + shDy, segW, sh, COL_SEG_SH);
            pushSegQuad(bx, by, segW, sh, isLit ? col : COL_SEG_OFF);
        }
    };

    // -------------------------------------------------------------------------
    // 1. HEADER: Circular Fist/Weapon Avatar (right) + Date/Players + Weather + TIME (left)
    // -------------------------------------------------------------------------
    const float avR = 32.0f * S;
    const float avCx = boxX + boxW * 0.5f;
    const float avCy = topY + 34.0f * S;
    const bool showAvatarCircle = Config::ShowWeaponBox();
    if (showAvatarCircle)
    {
        if (s_pBoldAvatarCircleTex)
        {
            const float texHalf = 40.0f * S;
            DrawTexturedRect(pDevice, s_pBoldAvatarCircleTex, avCx - texHalf, avCy - texHalf, texHalf * 2.0f, texHalf * 2.0f, 0xFFFFFFFF);
        }
        else
        {
            DrawCircleSolid(pDevice, avCx, avCy, avR, COL_BOX_BG, 48);
            DrawCircleBorder(pDevice, avCx, avCy, avR, (std::max)(1.2f, 1.5f * S), COL_AV_BOR, 48);
        }
    }

    IDirect3DTexture9* pActiveIcon = nullptr;
    if (weaponType > 0)
        pActiveIcon = GetWeaponTexture(pDevice, pPed);
    else if (Config::GetFistStyle() == 0 && s_pRpgFistCleanTexture)
        pActiveIcon = s_pRpgFistCleanTexture;
    else
        pActiveIcon = GetFistTexture(pDevice);
    if (pActiveIcon)
    {
        const float maxD = (weaponType > 0) ? (44.0f * S) : (48.0f * S);
        float drawW = maxD, drawH = maxD;
        UINT texW = 0, texH = 0;
        if (GetTextureDimensionsCached(pActiveIcon, texW, texH) && texH > 0)
        {
            const float asp = static_cast<float>(texW) / static_cast<float>(texH);
            if (asp > 1.0f) { drawW = maxD; drawH = maxD / asp; }
            else            { drawH = maxD; drawW = maxD * asp; }
        }
        const float ix = avCx - drawW * 0.5f;
        const float iy = avCy - drawH * 0.5f;
        if (!showAvatarCircle)
        {
            DrawTexturedRect(pDevice, pActiveIcon, ix, iy + 2.0f * S, drawW, drawH, D3DCOLOR_ARGB(75, 0, 0, 0));
        }
        DrawTexturedRect(pDevice, pActiveIcon, ix, iy, drawW, drawH, 0xFFFFFFFF);
    }

    // Row A: 22.04.2027   PLAYERS 55/1000
    {
        const int onlineCount = SampUtils::GetOnlinePlayersCount();
        char plBuf[24];
        sprintf_s(plBuf, "%d/1000", (onlineCount > 0 ? onlineCount : 1));

        const float wDate = MeasureTextWidthCached(fInfo, liveDate);
        const float wPlL  = MeasureTextWidthCached(fInfo, "PLAYERS");
        const float wPlV  = MeasureTextWidthCached(fInfo, plBuf);
        const float spInner = 5.0f * S;
        const float gapGrp  = 14.0f * S;
        const float rowY = topY + 1.0f * S;
        const float rowH = 16.0f * S;
        float cx = R - (wDate + gapGrp + wPlL + spInner + wPlV);
        queueText(fInfo, liveDate,  cx, rowY, wDate + 4.0f, rowH, COL_DIM,   DT_LEFT | DT_VCENTER, SH_MUTED);   cx += wDate + gapGrp;
        queueText(fInfo, "PLAYERS", cx, rowY, wPlL + 4.0f,  rowH, COL_DIM,   DT_LEFT | DT_VCENTER, SH_MUTED);   cx += wPlL + spInner;
        queueText(fInfo, plBuf,     cx, rowY, wPlV + 4.0f,  rowH, COL_WHITE, DT_LEFT | DT_VCENTER, SH_PRIMARY);
    }

    // Row B: T I M E + 22:22 + Weather icon on left
    if (Config::ShowClock())
    {
        const bool showSec = Config::ShowClockSeconds();
        queueText(fMicro, "T I M E", R - 90.0f * S, topY + 21.0f * S, 90.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
        const float secW = showSec ? (24.0f * S) : 0.0f;
        const float timeRight = R - secW;
        const float wTime = MeasureTextWidthCached(fTime, liveTime);
        const float timeY = topY + 31.0f * S;
        const float timeH = 42.0f * S;
        queueText(fTime, liveTime, timeRight - wTime - 8.0f * S, timeY, wTime + 8.0f * S, timeH, COL_WHITE, DT_RIGHT | DT_BOTTOM, SH_PRIMARY);
        if (showSec)
            queueText(fHp, liveSeconds, R - 26.0f * S, timeY + 17.0f * S, 26.0f * S, 20.0f * S, COL_DIM, DT_RIGHT | DT_BOTTOM, SH_MUTED);

        if (Config::ShowWeatherRpg())
        {
            int displayHour = (liveTime[0] && isdigit(static_cast<unsigned char>(liveTime[0]))) ? atoi(liveTime) : getLt().wHour;
            if (IDirect3DTexture9* pWeathTex = GetCurrentWeatherTexture(pDevice, displayHour))
            {
                const float maxSz = 26.0f * S;
                float ww = maxSz, wh = maxSz;
                UINT tw = 0, th = 0;
                if (GetTextureDimensionsCached(pWeathTex, tw, th) && th > 0)
                {
                    const float asp = static_cast<float>(tw) / static_cast<float>(th);
                    if (asp > 1.0f) { ww = maxSz; wh = maxSz / asp; }
                    else            { wh = maxSz; ww = maxSz * asp; }
                }
                const float wx = timeRight - wTime - 13.0f * S - ww;
                const float wy = timeY + (timeH - wh) * 0.5f + 1.0f * S;
                // True silhouette drop-shadow matching the exact weather icon shape
                DrawTexturedRect(pDevice, pWeathTex, wx,           wy + 1.8f * S, ww, wh, D3DCOLOR_ARGB(55, 0, 0, 0));
                DrawTexturedRect(pDevice, pWeathTex, wx - 1.0f * S, wy + 1.8f * S, ww, wh, D3DCOLOR_ARGB(28, 0, 0, 0));
                DrawTexturedRect(pDevice, pWeathTex, wx + 1.0f * S, wy + 1.8f * S, ww, wh, D3DCOLOR_ARGB(28, 0, 0, 0));
                DrawTexturedRect(pDevice, pWeathTex, wx,           wy + 2.8f * S, ww, wh, D3DCOLOR_ARGB(30, 0, 0, 0));
                DrawTexturedRect(pDevice, pWeathTex, wx, wy, ww, wh, 0xFFFFFFFF);
            }
        }
    }

    float curY = topY + 84.0f * S;

    // -------------------------------------------------------------------------
    // 2. ROW 1: CASH
    // -------------------------------------------------------------------------
    if (Config::MinShowMoney())
    {
        const float cy = curY + boxH * 0.5f;
        drawGlassBox(curY);
        if (s_pBoldCashCoinTex)
        {
            const float coinSz = 29.5f * S; // circle diameter ~25.8*S (matches HTML r=13 -> 26px)
            DrawTexturedRect(pDevice, s_pBoldCashCoinTex, boxX + (boxW - coinSz) * 0.5f, cy - coinSz * 0.5f, coinSz, coinSz, 0xFFFFFFFF);
        }
        else if (s_pRpgCashTexture)
        {
            const float iconSz = 28.0f * S;
            DrawTexturedRect(pDevice, s_pRpgCashTexture, boxX + (boxW - iconSz) * 0.5f, cy - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
        }
        else
        {
            DrawCircleSolid(pDevice, boxX + boxW * 0.5f, cy, 13.0f * S, COL_WHITE, 32);
            queueText(fHp, "$", boxX, curY, boxW, boxH, D3DCOLOR_ARGB(255, 17, 17, 17), DT_CENTER | DT_VCENTER, 0);
        }

        CPlayerInfo* pInfo = pPed->GetPlayerInfoForThisPlayerPed();
        const int money = pInfo ? pInfo->m_nMoney : CWorld::Players[0].m_nMoney;
        static int s_bMoneyVal = INT_MIN;
        static std::string s_bMoneyStr;
        static bool s_bMoneyInited = false;
        static int s_bLastMoney = 0;
        static int s_bCashDelta = 0;
        static LARGE_INTEGER s_bQpcFreq = { 0 };
        static LONGLONG s_bCashDeltaQpc = 0;
        if (money != s_bMoneyVal)
        {
            s_bMoneyVal = money;
            s_bMoneyStr = FormatMoneyDots(money);
        }
        if (!s_bMoneyInited)
        {
            s_bMoneyInited = true;
            s_bLastMoney = money;
        }
        else if (money != s_bLastMoney)
        {
            if (s_bQpcFreq.QuadPart == 0)
                QueryPerformanceFrequency(&s_bQpcFreq);
            LARGE_INTEGER nowQpc;
            QueryPerformanceCounter(&nowQpc);
            s_bCashDelta = money - s_bLastMoney;
            s_bLastMoney = money;
            s_bCashDeltaQpc = nowQpc.QuadPart;
        }
        if (s_bCashDelta != 0 && s_bCashDeltaQpc != 0 && s_bQpcFreq.QuadPart > 0)
        {
            LARGE_INTEGER nowQpc;
            QueryPerformanceCounter(&nowQpc);
            const double elapsed = static_cast<double>(nowQpc.QuadPart - s_bCashDeltaQpc) / static_cast<double>(s_bQpcFreq.QuadPart);
            if (elapsed >= 2.45)
                s_bCashDelta = 0;
            else if (elapsed >= 0.0)
            {
                float alphaNorm = 1.0f, offsetY = 0.0f, popScale = 1.0f;
                if (elapsed < 0.28)
                {
                    const float u = static_cast<float>(elapsed / 0.28);
                    const float inv = 1.0f - u;
                    const float slideEase = 1.0f - (inv * inv * inv);
                    alphaNorm = sinf(std::clamp(static_cast<float>(elapsed / 0.14), 0.0f, 1.0f) * 1.5707963f);
                    offsetY = (9.0f * (1.0f - slideEase) - 1.5f * slideEase) * S;
                    popScale = 0.86f + 0.14f * slideEase + sinf(u * 3.14159265f) * 0.035f * (1.0f - u);
                }
                else if (elapsed < 1.85)
                {
                    offsetY = (-1.5f - static_cast<float>((elapsed - 0.28) / 1.57) * 4.5f) * S;
                }
                else
                {
                    const float outU = std::clamp(static_cast<float>((elapsed - 1.85) / 0.60), 0.0f, 1.0f);
                    const float outEase = outU * outU;
                    alphaNorm = 1.0f - outEase;
                    offsetY = (-6.0f - outEase * 8.0f) * S;
                    popScale = 1.0f - outEase * 0.06f;
                }
                const BYTE fillAlpha = static_cast<BYTE>(std::clamp(alphaNorm * 255.0f, 0.0f, 255.0f));
                std::string deltaStr = (s_bCashDelta > 0 ? "+$" : "-$") + FormatMoneyDots(std::abs(s_bCashDelta));
                const int fontPx = static_cast<int>(roundf(13.5f * S));
                if (EnsureCashDeltaTexture(pDevice, deltaStr, s_bCashDelta > 0, fontPx, S))
                {
                    const float texW = static_cast<float>(s_cashDeltaTexW);
                    const float texH = static_cast<float>(s_cashDeltaTexH);
                    const float drawW = texW * popScale;
                    const float drawH = texH * popScale;
                    const float padScaled = 5.0f * popScale;
                    const float drawX = (R - 54.0f * S + padScaled) - drawW;
                    const float centerYDelta = curY + 2.0f * S + ((texH - 10.0f) * 0.5f) + offsetY;
                    DrawTexturedRect(pDevice, s_pCashDeltaTex, drawX, centerYDelta - drawH * 0.5f, drawW, drawH, D3DCOLOR_ARGB(fillAlpha, 255, 255, 255));
                }
            }
        }
        queueText(fMicro, "C A S H", R - 90.0f * S, curY + 2.0f * S, 90.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
        queueText(fCash, s_bMoneyStr.c_str(), R - 220.0f * S, curY + 14.0f * S, 220.0f * S, 30.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
        curY += boxH + rowGap;
    }

    // -------------------------------------------------------------------------
    // 3 + 4. HEALTH & ARMOUR (Respects Bars: Separate / Twin Strips / Single 50/50 Bar)
    // -------------------------------------------------------------------------
    {
        const float maxHealth = pPed->m_fMaxHealth > 0.0f ? pPed->m_fMaxHealth : 100.0f;
        const bool isGodHp = (pPed->m_fHealth > 1000.0f) || (pPed->bInvulnerable) ||
                             (pPed->bBulletProof && pPed->bExplosionProof && pPed->bFireProof) ||
                             (CHud::m_ItemToFlash == 4);
        const bool isGodAp = (pPed->m_fArmour > 1000.0f) || (CHud::m_ItemToFlash == 3);
        const bool blipCycle = ((GetTickCount() / 180u) % 2u == 0u);
        const float hpRatio = (pPed->m_fHealth > 1000.0f) ? 1.0f : std::clamp(pPed->m_fHealth / maxHealth, 0.0f, 1.0f);
        const float apRatio = (pPed->m_fArmour > 1000.0f) ? 1.0f : std::clamp(pPed->m_fArmour / 100.0f, 0.0f, 1.0f);
        const int hpPct = static_cast<int>(roundf(hpRatio * 100.0f));
        const int apPct = static_cast<int>(roundf(apRatio * 100.0f));
        const bool isLowHp = (hpPct > 0 && hpPct < 30);

        DWORD hpFill = isLowHp ? COL_HP_LOW : COL_HP_NORMAL;
        if ((isGodHp || (hpRatio > 0.0f && hpRatio <= 0.15f)) && blipCycle)
            hpFill = COL_WHITE;
        DWORD apFill = (isGodAp && blipCycle) ? COL_WHITE : COL_AP_FILL;

        char hpBuf[16], apBuf[16];
        if (pPed->m_fHealth > 1000.0f) sprintf_s(hpBuf, "GOD");
        else sprintf_s(hpBuf, "%d%%", hpPct);
        if (pPed->m_fArmour > 1000.0f) sprintf_s(apBuf, "GOD");
        else sprintf_s(apBuf, "%d%%", apPct);

        auto drawHeartIcon = [&](float cy) {
            if (s_pBoldHeartTex)
            {
                const float heartSz = 27.5f * S;
                DrawTexturedRect(pDevice, s_pBoldHeartTex, boxX + (boxW - heartSz) * 0.5f, cy - heartSz * 0.5f, heartSz, heartSz, hpFill);
            }
            else if (s_pRpgHeartTexture)
            {
                const float iconSz = 31.0f * S;
                DrawTexturedRect(pDevice, s_pRpgHeartTexture, boxX + (boxW - iconSz) * 0.5f, cy - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
            }
            else
                DrawVectorHeart(pDevice, boxX + boxW * 0.5f, cy, 9.5f * S, hpFill, 0);
        };

        auto drawShieldIcon = [&](float cy) {
            const float iconSz = 26.0f * S;
            if (s_pRpgShieldTexture)
                DrawTexturedRect(pDevice, s_pRpgShieldTexture, boxX + (boxW - iconSz) * 0.5f, cy - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
            else
                DrawVectorShield(pDevice, boxX + (boxW - 16.0f * S) * 0.5f, cy - 9.0f * S, 16.0f * S, 18.0f * S, apFill, 0);
        };

        if (Config::MergeHpArmour())
        {
            const float cy = curY + boxH * 0.5f;
            const bool hasArmour = Config::MinShowArmour() && (pPed->m_fArmour > 0.0f);
            const bool showShield = hasArmour && (apRatio >= hpRatio);
            drawGlassBox(curY, (isGodHp || (hasArmour && isGodAp)) && blipCycle);
            if (showShield) drawShieldIcon(cy);
            else            drawHeartIcon(cy);

            if (Config::GetHpArmourBarMode() == 2)
            {
                // Mode 2: Single 50/50 Bar (12 segments HP left + 12 segments AP right when armour > 0)
                if (hasArmour)
                {
                    const float wHpL = MeasureTextWidthCached(fMicro, "H P");
                    const float wHpV = MeasureTextWidthCached(fHp, hpBuf);
                    const float wApV = MeasureTextWidthCached(fHp, apBuf);
                    const float wApL = MeasureTextWidthCached(fMicro, "A P");
                    const float sp = 5.5f * S;
                    queueText(fMicro, "H P", barStartX,                curY + 5.0f * S, wHpL + 4.0f, 12.0f * S, COL_DIM,   DT_LEFT | DT_VCENTER, SH_MUTED);
                    queueText(fHp,    hpBuf, barStartX + wHpL + sp,    curY + 2.0f * S, wHpV + 6.0f, 18.0f * S, COL_WHITE, DT_LEFT | DT_VCENTER, SH_PRIMARY);
                    queueText(fHp,    apBuf, R - wApV - 4.0f,          curY + 2.0f * S, wApV + 4.0f, 18.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
                    queueText(fMicro, "A P", R - wApV - sp - wApL - 4.0f, curY + 5.0f * S, wApL + 4.0f, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
                    drawSplitSegmentedBar(curY + 26.5f * S, hpRatio, hpFill, apRatio, apFill);
                }
                else
                {
                    queueText(fMicro, "H E A L T H", R - 148.0f * S, curY + 5.0f * S, 88.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
                    queueText(fHp, hpBuf, R - 56.0f * S, curY + 2.0f * S, 56.0f * S, 18.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
                    drawSegmentedBar(curY + 26.5f * S, hpRatio, hpFill);
                }
            }
            else
            {
                // Mode 1: Twin Strips (Merged) — AP strip on top, HP strip below (matches RPG Compact)
                const float wHpL = MeasureTextWidthCached(fMicro, "H P");
                const float wHpV = MeasureTextWidthCached(fHp, hpBuf);
                const float wApV = MeasureTextWidthCached(fHp, apBuf);
                const float wApL = MeasureTextWidthCached(fMicro, "A P");
                const float sp = 5.5f * S;
                queueText(fMicro, "H P", barStartX,             curY + 4.0f * S, wHpL + 4.0f, 12.0f * S, COL_DIM,   DT_LEFT | DT_VCENTER, SH_MUTED);
                queueText(fHp,    hpBuf, barStartX + wHpL + sp, curY + 1.0f * S, wHpV + 6.0f, 17.0f * S, COL_WHITE, DT_LEFT | DT_VCENTER, SH_PRIMARY);
                queueText(fHp,    apBuf, R - wApV - 4.0f,       curY + 1.0f * S, wApV + 4.0f, 17.0f * S, hasArmour ? COL_WHITE : COL_DIM, DT_RIGHT | DT_VCENTER, hasArmour ? SH_PRIMARY : SH_MUTED);
                queueText(fMicro, "A P", R - wApV - sp - wApL - 4.0f, curY + 4.0f * S, wApL + 4.0f, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
                drawSegmentedBar(curY + 21.0f * S, hasArmour ? apRatio : 0.0f, apFill, 7.5f);
                drawSegmentedBar(curY + 32.5f * S, hpRatio, hpFill, 7.5f);
            }
            curY += boxH + rowGap;
        }
        else
        {
            // Mode 0: Separate (2 Rows) — Health row, then Armour row when > 0
            {
                const float cy = curY + boxH * 0.5f;
                drawGlassBox(curY, isGodHp && blipCycle);
                drawHeartIcon(cy);
                queueText(fMicro, "H E A L T H", R - 148.0f * S, curY + 5.0f * S, 88.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
                queueText(fHp, hpBuf, R - 56.0f * S, curY + 2.0f * S, 56.0f * S, 18.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
                drawSegmentedBar(curY + 26.5f * S, hpRatio, hpFill);
                curY += boxH + rowGap;
            }
            if (Config::MinShowArmour() && pPed->m_fArmour > 0.0f)
            {
                const float cy = curY + boxH * 0.5f;
                drawGlassBox(curY, isGodAp && blipCycle);
                drawShieldIcon(cy);
                queueText(fMicro, "A R M O U R", R - 148.0f * S, curY + 5.0f * S, 88.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
                queueText(fHp, apBuf, R - 56.0f * S, curY + 2.0f * S, 56.0f * S, 18.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
                drawSegmentedBar(curY + 26.5f * S, apRatio, apFill);
                curY += boxH + rowGap;
            }
        }
    }

    // -------------------------------------------------------------------------
    // 5. ROW 4: OXYGEN (only when submerged)
    // -------------------------------------------------------------------------
    {
        static DWORD s_bLastSubTick = 0;
        const bool isSub = IsPlayerPedSubmerged(pPed);
        const DWORD nowT = GetTickCount();
        if (isSub) s_bLastSubTick = nowT;
        if (Config::ShowBreath() && (isSub || (nowT - s_bLastSubTick) < 2500u))
        {
            const float maxB = GetPlayerMaxBreath();
            const float rawB = (pPed && pPed->m_pPlayerData) ? pPed->m_pPlayerData->m_fBreath : maxB;
            const float bRatio = std::clamp(rawB / maxB, 0.0f, 1.0f);
            if (isSub || bRatio < 0.99f)
            {
                const float cy = curY + boxH * 0.5f;
                DWORD bCol = (bRatio <= 0.20f && ((nowT / 250u) % 2u == 0u)) ? COL_HP_LOW : COL_OXY_FILL;
                drawGlassBox(curY);
                const float iconSz = 26.0f * S;
                if (s_pRpgOxygenTexture)
                    DrawTexturedRect(pDevice, s_pRpgOxygenTexture, boxX + (boxW - iconSz) * 0.5f, cy - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
                else
                    DrawVectorOxygen(pDevice, boxX + boxW * 0.5f, cy, 8.0f * S, bCol, 0);

                char oxyBuf[16];
                sprintf_s(oxyBuf, "%d%%", static_cast<int>(roundf(bRatio * 100.0f)));
                queueText(fMicro, "O X Y G E N", R - 148.0f * S, curY + 5.0f * S, 88.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
                queueText(fHp, oxyBuf, R - 56.0f * S, curY + 2.0f * S, 56.0f * S, 18.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
                drawSegmentedBar(curY + 26.5f * S, bRatio, bCol);
                curY += boxH + rowGap;
            }
        }
    }

    // -------------------------------------------------------------------------
    // 6. ROW 5: WEAPON & AMMO (only when holding a weapon)
    // -------------------------------------------------------------------------
    if (Config::MinShowAmmo() && weaponType > 0)
    {
        const float cy = curY + boxH * 0.5f;
        drawGlassBox(curY);
        if (pActiveIcon)
        {
            const float maxW = 42.0f * S, maxH = 28.0f * S;
            float dw = maxW, dh = maxH;
            UINT tw = 0, th = 0;
            if (GetTextureDimensionsCached(pActiveIcon, tw, th) && th > 0)
            {
                const float asp = static_cast<float>(tw) / static_cast<float>(th);
                if (asp > (maxW / maxH)) { dw = maxW; dh = maxW / asp; }
                else                     { dh = maxH; dw = maxH * asp; }
            }
            DrawTexturedRect(pDevice, pActiveIcon, boxX + (boxW - dw) * 0.5f, cy - dh * 0.5f, dw, dh, 0xFFFFFFFF);
        }
        const char* wpName = GetWeaponDisplayName(weaponType);
        queueText(fMicro, wpName, R - 190.0f * S, curY + 4.0f * S, 190.0f * S, 12.0f * S, COL_DIM, DT_RIGHT | DT_VCENTER, SH_MUTED);
        if (totalAmmo > 0)
        {
            char ammoBuf[32];
            if (clipAmmo > 0 && totalAmmo > clipAmmo)
                sprintf_s(ammoBuf, "%u / %u", clipAmmo, totalAmmo - clipAmmo);
            else
                sprintf_s(ammoBuf, "%u", totalAmmo);
            queueText(fCash, ammoBuf, R - 190.0f * S, curY + 15.0f * S, 190.0f * S, 27.0f * S, COL_WHITE, DT_RIGHT | DT_VCENTER, SH_PRIMARY);
        }
        curY += boxH + rowGap;
    }

    // -------------------------------------------------------------------------
    // 7. ROW 6: WANTED STARS (when wanted > 0)
    // -------------------------------------------------------------------------
    if (Config::ShowStars())
    {
        const int wanted = GetPlayerWantedLevelSafe(pPed);
        if (wanted > 0)
        {
            const float cy = curY + boxH * 0.5f;
            drawGlassBox(curY);
            const float iconSz = 26.0f * S;
            if (s_pRpgStarTexture)
                DrawTexturedRect(pDevice, s_pRpgStarTexture, boxX + (boxW - iconSz) * 0.5f, cy - iconSz * 0.5f, iconSz, iconSz, 0xFFFFFFFF);
            else
                DrawVectorStar(pDevice, boxX + boxW * 0.5f, cy, 8.5f * S, D3DCOLOR_ARGB(255, 245, 158, 11), 0);

            queueText(fMicro, "W A N T E D", R - 140.0f * S, curY + 5.0f * S, 140.0f * S, 12.0f * S, D3DCOLOR_ARGB(255, 251, 191, 36), DT_RIGHT | DT_VCENTER, 110);
            const float starSz = 16.0f * S;
            const float starGap = 4.0f * S;
            const float totalW = static_cast<float>(wanted) * starSz + static_cast<float>(wanted - 1) * starGap;
            const float startX = R - totalW;
            const float sy = curY + 23.0f * S;
            for (int i = 0; i < wanted; ++i)
            {
                const float sx = startX + static_cast<float>(i) * (starSz + starGap);
                if (s_pRpgStarTexture)
                {
                    DrawTexturedRect(pDevice, s_pRpgStarTexture, sx, sy + 1.5f * S, starSz, starSz, D3DCOLOR_ARGB(70, 0, 0, 0));
                    DrawTexturedRect(pDevice, s_pRpgStarTexture, sx, sy, starSz, starSz, 0xFFFFFFFF);
                }
                else
                    DrawVectorStar(pDevice, sx + starSz * 0.5f, sy + starSz * 0.5f, starSz * 0.45f, D3DCOLOR_ARGB(255, 245, 158, 11), 0);
            }
            curY += boxH + rowGap;
        }
    }

    // Flush all 24-segment bars in 1 primitive draw call
    if (!s_segVerts.empty())
    {
        Setup2DPrimitiveStates(pDevice);
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_HUD2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(s_segVerts.size() / 3), s_segVerts.data(), sizeof(HudVertex2D));
    }

    // Flush all queued text with soft CSS-style drop-shadow
    for (int i = 0; i < textCount; ++i)
    {
        const BoldTextCmd& c = textCmds[i];
        DrawTextWithSoftShadow(c.font, c.text, c.x, c.y, c.w, c.h, c.col, c.shA, c.fmt | DT_SINGLELINE);
    }

    RenderAdminReportsBadge(pDevice, rightEdge, curY, scale);
}

void CardHud::RenderAdminReportsBadge(IDirect3DDevice9* pDevice, float rightEdge, float curY, float scale)
{
    ID3DXFont* pFont = s_pFontSmall ? s_pFontSmall : s_pFontLabel;
    if (!pFont)
        return;

    auto measureW = [&](const char* txt) -> float {
        return MeasureTextWidthCached(pFont, txt);
    };

    const float pillH    = 22.0f * scale;
    const float rad      = 4.0f * scale;
    const float padLeft  = 12.0f * scale;
    const float padRight = 11.0f * scale;
    const DWORD bgCol    = D3DCOLOR_ARGB(215, 14, 14, 22);

    // 1. Wanted / Jail decay countdown (floating outlined Inter text, no dark box)
    std::string timerLbl, timerVal;
    bool timerIsJail = false;
    if (SampUtils::GetWantedJailTimer(timerLbl, timerVal, timerIsJail))
    {
        const bool isUrgent = timerIsJail ||
            (timerVal.find("sec") != std::string::npos) ||
            (timerVal.find("Sec") != std::string::npos);

        const float lblGap = 5.0f * scale;
        const float wLbl   = measureW(timerLbl.c_str());
        const float wVal   = measureW(timerVal.c_str());
        const float lineH  = 16.0f * scale;
        const float lineY  = curY + 2.0f * scale;

        const DWORD valCol = isUrgent
            ? D3DCOLOR_ARGB(255, 248, 113, 113)
            : D3DCOLOR_ARGB(255, 251, 191, 36);

        float tx = rightEdge - (wLbl + lblGap + wVal);
        DrawTextWithCrispOutline(pFont, timerLbl.c_str(), tx, lineY, wLbl + 4.0f, lineH, COL_TEXT2, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        tx += wLbl + lblGap;
        DrawTextWithCrispOutline(pFont, timerVal.c_str(), tx, lineY, wVal + 4.0f, lineH, valCol, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);

        curY = lineY + lineH + 2.0f * scale;
    }

    // 2. Admin Reports / Cheaters badge
    int reports = 0, cheaters = -1;
    if (!SampUtils::GetAdminReportsStatus(reports, cheaters))
        return;

    char repNum[16], cheatNum[16];
    sprintf_s(repNum, "%d", reports);
    sprintf_s(cheatNum, "%d", cheaters >= 0 ? cheaters : 0);

    const char* sRepLbl   = "REPORTS";
    const char* sSep      = "/";
    const char* sCheatLbl = "CHEATERS";

    const float wRepLbl   = measureW(sRepLbl);
    const float wRepNum   = measureW(repNum);
    const float wSep      = (cheaters >= 0) ? measureW(sSep) : 0.0f;
    const float wCheatLbl = (cheaters >= 0) ? measureW(sCheatLbl) : 0.0f;
    const float wCheatNum = (cheaters >= 0) ? measureW(cheatNum) : 0.0f;

    const float lblGap    = 5.0f * scale;
    const float sepGap    = 8.0f * scale;
    float contentW        = wRepLbl + lblGap + wRepNum;
    if (cheaters >= 0)
        contentW += sepGap + wSep + sepGap + wCheatLbl + lblGap + wCheatNum;
    const float pillW     = padLeft + contentW + padRight;
    const float pillX     = rightEdge - pillW;
    const float pillY     = curY + 5.0f * scale;

    const bool hasCheaters = (cheaters > 0);
    const DWORD accentCol  = hasCheaters
        ? D3DCOLOR_ARGB(255, 239, 68, 68)   // Red (#EF4444) when cheaters > 0
        : D3DCOLOR_ARGB(255, 139, 92, 246); // MODURI.RO Purple (#8B5CF6) when reports > 0
    const DWORD borderCol  = hasCheaters
        ? D3DCOLOR_ARGB(165, 239, 68, 68)
        : D3DCOLOR_ARGB(140, 139, 92, 246);

    DrawRoundedRect(pDevice, pillX, pillY, pillW, pillH, rad, bgCol);
    DrawRoundedBorder(pDevice, pillX, pillY, pillW, pillH, rad, 1.0f * scale, borderCol);
    // Left 2.5px status accent bar
    DrawRoundedRect(pDevice, pillX + 1.0f * scale, pillY + 3.0f * scale, 2.5f * scale, pillH - 6.0f * scale, 1.0f * scale, accentCol);

    const DWORD colActive = D3DCOLOR_ARGB(255, 239, 68, 68);
    const DWORD colZero   = D3DCOLOR_ARGB(255, 232, 232, 240);
    const DWORD colSep    = D3DCOLOR_ARGB(180, 154, 154, 176);

    const float textY = pillY - 0.5f * scale;
    float tx = pillX + padLeft;
    DrawTextWithCrispOutline(pFont, sRepLbl, tx, textY, wRepLbl + 4.0f, pillH, COL_TEXT2, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    tx += wRepLbl + lblGap;
    DrawTextWithCrispOutline(pFont, repNum, tx, textY, wRepNum + 4.0f, pillH, (reports > 0) ? colActive : colZero, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    tx += wRepNum;

    if (cheaters >= 0)
    {
        tx += sepGap;
        DrawTextWithCrispOutline(pFont, sSep, tx, textY, wSep + 4.0f, pillH, colSep, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        tx += wSep + sepGap;
        DrawTextWithCrispOutline(pFont, sCheatLbl, tx, textY, wCheatLbl + 4.0f, pillH, COL_TEXT2, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        tx += wCheatLbl + lblGap;
        DrawTextWithCrispOutline(pFont, cheatNum, tx, textY, wCheatNum + 4.0f, pillH, (cheaters > 0) ? colActive : colZero, COL_OUTLINE, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }
}
void CardHud::RenderFPSCounter(IDirect3DDevice9* pDevice, float scale)
{
    if (s_rpgCurrentFps <= 0) return;
    char s_fpsBuffer[32];
    sprintf_s(s_fpsBuffer, "%d FPS", s_rpgCurrentFps);
    DWORD fpsColor = (s_rpgCurrentFps >= 55) ? D3DCOLOR_ARGB(255, 121, 240, 121) :
                     (s_rpgCurrentFps >= 30) ? D3DCOLOR_ARGB(255, 250, 204, 21) :
                                              D3DCOLOR_ARGB(255, 239, 68, 68);
    const int sizeSetting = std::clamp(Config::GetFpsSize(), 0, 2); // 0 = Small, 1 = Medium, 2 = Large
    ID3DXFont* pFont = s_pFontFps[sizeSetting] ? s_pFontFps[sizeSetting] : (s_pFontLabel ? s_pFontLabel : s_pFontSmall);
    if (!pFont) return;
    float textW = 0.0f, textH = 0.0f;
    MeasureTextSizeCached(pFont, s_fpsBuffer, textW, textH);
    if (textW < 30.0f) textW = 60.0f;
    if (textH < 12.0f) textH = 18.0f;
    D3DVIEWPORT9 vp;
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float marginX = Config::GetFpsOffsetX() * scale;
    const float marginY = Config::GetFpsOffsetY() * scale;
    float fpsX = marginX;
    float fpsY = marginY;
    const int posSetting = Config::GetFpsPosition(); // 0=Top-Left, 1=Top-Right, 2=Bottom-Left, 3=Bottom-Right, 4=Top-Center, 5=Bottom-Center
    switch (posSetting)
    {
    case 0: // Top-Left
        fpsX = marginX;
        fpsY = marginY;
        break;
    case 1: // Top-Right
        fpsX = screenW - marginX - textW;
        fpsY = marginY;
        break;
    case 2: // Bottom-Left
        fpsX = marginX;
        fpsY = screenH - marginY - textH;
        break;
    case 3: // Bottom-Right
        fpsX = screenW - marginX - textW;
        fpsY = screenH - marginY - textH;
        break;
    case 4: // Top-Center
        fpsX = (screenW - textW) * 0.5f;
        fpsY = marginY;
        break;
    case 5: // Bottom-Center
        fpsX = (screenW - textW) * 0.5f;
        fpsY = screenH - marginY - textH;
        break;
    default:
        fpsX = marginX;
        fpsY = marginY;
        break;
    }
    if (fpsX < 0.0f) fpsX = 0.0f;
    if (fpsY < 0.0f) fpsY = 0.0f;
    if (fpsX > screenW - textW) fpsX = (screenW > textW) ? (screenW - textW) : 0.0f;
    if (fpsY > screenH - textH) fpsY = (screenH > textH) ? (screenH - textH) : 0.0f;
    DrawTextWithOutline(pFont, s_fpsBuffer, fpsX, fpsY, textW + 6.0f, textH + 4.0f, fpsColor, D3DCOLOR_ARGB(195, 0, 0, 0), DT_LEFT | DT_SINGLELINE, 1.0f);
}
void CardHud::Render()
{
    // Always sync HUD hooks & server clock state every frame (even when disabled!)
    Update();

    if (!Config::IsEnabled()) return;


    CPlayerPed* pPed = FindPlayerPed(0);
    if (!pPed) return;
    // Block when game is paused
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive) return;
    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(
        *reinterpret_cast<uintptr_t*>(0xC97C28));
    if (!pDevice) return;
    HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if ((hwnd && IsIconic(hwnd)) || pDevice->TestCooperativeLevel() != D3D_OK)
        return;
    D3DVIEWPORT9 vp;
    if (FAILED(pDevice->GetViewport(&vp)) || vp.Width == 0 || vp.Height == 0)
        return;
    EnsureFonts(pDevice, vp.Height);
    EnsureFistTextures(pDevice);
    const LARGE_INTEGER tCap0 = PerfLog::Now();
    static IDirect3DDevice9* s_cachedSbDev = nullptr;
    if (s_pCachedStateBlock && s_cachedSbDev != pDevice)
    {
        s_pCachedStateBlock->Release();
        s_pCachedStateBlock = nullptr;
        s_cachedSbDev = nullptr;
    }
    if (!s_pCachedStateBlock)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pCachedStateBlock)) || !s_pCachedStateBlock)
            return;
        s_cachedSbDev = pDevice;
    }
    s_pCachedStateBlock->Capture();
    // Save camera & projection matrices (D3DSBT_ALL does NOT save transform matrices)
    D3DMATRIX matWorld, matView, matProj;
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);
    PerfLog::AddTicks(PerfLog::g_acc.captureSB, tCap0);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float resScale = (screenH > 0.0f) ? (screenH / 1080.0f) : 1.0f;
    const float scale = Config::GetScale() * resScale;
    static bool s_loggedRes = false;
    if (!s_loggedRes)
    {
        s_loggedRes = true;
        Log("[CardHUD] Viewport: %.0fx%.0f, RsGlobal: %dx%d, resScale: %.3f, configScale: %.2f, totalScale: %.3f\n",
            screenW, screenH, RsGlobal.maximumWidth, RsGlobal.maximumHeight, resScale, Config::GetScale(), scale);
    }
    s_activeRenderDevice = pDevice;
    s_textBatchActive = false;
    s_legacySpriteActive = false;
    ClearPendingTextBuckets();
    s_primitiveStatesDirty = true;  // first Setup2DPrimitiveStates call must run
    s_texRectStatesDirty = true;    // first DrawTexturedRect call must set sampler/stage states
    if (Config::GetHudStyle() == 1)
    {
        RenderMinimalistHud(pDevice, pPed, scale, screenW);
    }
    else if (Config::GetHudStyle() == 2)
    {
        RenderGta6Hud(pDevice, pPed, scale, screenW);
    }
    else if (Config::GetHudStyle() == 3)
    {
        RenderRpgHud(pDevice, pPed, scale, screenW);
    }
    else if (Config::GetHudStyle() == 4)
    {
        RenderDigitalBoldHud(pDevice, pPed, scale, screenW);
    }
    else if (Config::GetHudStyle() == 5)
    {
        RenderEssentialHud(pDevice, pPed, essentialScale(screenH), screenW);
    }
    else
    {
        RenderCardHud(pDevice, pPed, scale, screenW);
    }
    if (Config::ShowFPS())
    {
        RenderFPSCounter(pDevice, scale);
    }
    // Flush any pending batched text before restoring the D3D9 state block
    FlushTextBatch();
    s_activeRenderDevice = nullptr;
    const LARGE_INTEGER tApp0 = PerfLog::Now();
    // Restore captured D3D9 state
    if (s_pCachedStateBlock)
        s_pCachedStateBlock->Apply();
    // Restore World, View, Projection transforms
    pDevice->SetTransform(D3DTS_WORLD, &matWorld);
    pDevice->SetTransform(D3DTS_VIEW, &matView);
    pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
    pDevice->SetViewport(&vp);
    // Invalidate RenderWare texture/shader cache
    *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    PerfLog::AddTicks(PerfLog::g_acc.applySB, tApp0);
}
