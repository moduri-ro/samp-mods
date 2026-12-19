#include "MapOverlay.h"
#include "../../../shared/MapStatus.h"
#include "../../../shared/MapAssetDirectory.h"
#include "Config.h"
#include "GpsPath.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "SettingsMenu.h"
#include "plugin.h"
#include "RenderWare.h"
#include "CPlayerPed.h"
#include "CTimer.h"
#include "CMenuManager.h"
#include "CCamera.h"
#include "CRadar.h"
#include "CPools.h"
#include "CVehicle.h"
#include "CEntryExit.h"
#include "CFileLoader.h"
#include "CTheScripts.h"
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
    IDirect3DTexture9* g_pMapTexture = nullptr;
    IDirect3DTexture9* g_pPlayerTexture = nullptr;
    IDirect3DTexture9* g_pMarkerTexture = nullptr;
    IDirect3DTexture9* g_pCustomIconTextures[64] = { nullptr };
    bool g_bCustomIconChecked[64] = { false };
    RwTexDictionary* g_pBlipTxd = nullptr;
    bool g_bBlipTxdChecked = false;
    IDirect3DTexture9* g_pDeIconTextures[64] = { nullptr };
    bool g_bDeIconChecked[64] = { false };
    bool g_bCustomIconsDirChecked = false;
    bool g_bHasCustomIconsDir = false;
    IDirect3DDevice9* g_pTexDevice = nullptr;
    IDirect3DDevice9* g_pLastSeenDevice = nullptr;
    int g_stableDevFrames = 0;
    int g_prewarmStage = 0;
    int g_prewarmIconIdx = 1;
    bool g_loggedActive = false;
    ID3DXFont* g_pGpsFont = nullptr;
    int g_gpsFontHeight = 0;

    struct Vertex2D
    {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    constexpr DWORD FVF_VERTEX2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

    struct VertexLine2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_VERTEXLINE2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    std::string FindAssetPath(const std::string& filename)
    {
        std::string modDir = Config::GetModuleDir();
        if (!modDir.empty())
        {
            std::string candidate = modDir + filename;
            if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
                return candidate;

            candidate = modDir + "MapaPeM\\" + filename;
            if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
                return candidate;
        }

        auto root = MapAssetDirectory::ForModule(nullptr);

        std::string candidate = std::string(root) + "MapaPeM\\" + filename;
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;

        candidate = std::string(root) + "The-Definitive-UI.SA\\" + filename;
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;

        candidate = std::string(root) + "resource\\mapa_pe_m\\" + filename;
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;

        candidate = std::string(root) + "moonloader\\resource\\mapa_pe_m\\" + filename;
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;

        candidate = std::string(root) + filename;
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;

        return "";
    }

    bool HasCustomIconsDir()
    {
        if (!g_bCustomIconsDirChecked)
        {
            g_bCustomIconsDirChecked = true;
            auto isDir = [](const std::string& p) {
                DWORD attr = GetFileAttributesA(p.c_str());
                return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
            };
            std::string modDir = Config::GetModuleDir();
            if (!modDir.empty() && (isDir(modDir + "icons") || isDir(modDir + "MapaPeM\\icons")))
                g_bHasCustomIconsDir = true;
            else
            {
                auto root = MapAssetDirectory::ForModule(nullptr);
                if (isDir(std::string(root) + "MapaPeM\\icons") ||
                    isDir(std::string(root) + "The-Definitive-UI.SA\\icons") ||
                    isDir(std::string(root) + "resource\\mapa_pe_m\\icons") ||
                    isDir(std::string(root) + "moonloader\\resource\\mapa_pe_m\\icons") ||
                    isDir(std::string(root) + "icons"))
                {
                    g_bHasCustomIconsDir = true;
                }
            }
        }
        return g_bHasCustomIconsDir;
    }

    void EnsureBlipTxdLoaded()
    {
        if (!g_bBlipTxdChecked)
        {
            g_bBlipTxdChecked = true;
            std::string txdPath = FindAssetPath("blip.txd");
            if (!txdPath.empty())
                g_pBlipTxd = CFileLoader::LoadTexDictionary(txdPath.c_str());
        }
    }

    IDirect3DTexture9* RwTextureToD3D9(IDirect3DDevice9* pDevice, RwTexture* rwTex)
    {
        if (!pDevice || !rwTex)
            return nullptr;

        RwRaster* raster = RwTextureGetRaster(rwTex);
        if (!raster)
            return nullptr;

        const int w = RwRasterGetWidth(raster);
        const int h = RwRasterGetHeight(raster);
        if (w <= 0 || h <= 0)
            return nullptr;

        RwImage* img = RwImageCreate(w, h, 32);
        if (!img)
            return nullptr;
        if (!RwImageAllocatePixels(img))
        {
            RwImageDestroy(img);
            return nullptr;
        }
        if (!RwImageSetFromRaster(img, raster))
        {
            RwImageFreePixels(img);
            RwImageDestroy(img);
            return nullptr;
        }

        IDirect3DTexture9* d3dTex = nullptr;
        if (FAILED(pDevice->CreateTexture(static_cast<UINT>(w), static_cast<UINT>(h), 1, 0,
                                          D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &d3dTex, nullptr)) || !d3dTex)
        {
            RwImageFreePixels(img);
            RwImageDestroy(img);
            return nullptr;
        }

        D3DLOCKED_RECT locked{};
        if (SUCCEEDED(d3dTex->LockRect(0, &locked, nullptr, 0)))
        {
            RwUInt8* src = RwImageGetPixels(img);
            const int srcStride = RwImageGetStride(img);
            const int dstStride = locked.Pitch;
            for (int y = 0; y < h; ++y)
            {
                RwUInt8* rowSrc = src + y * srcStride;
                RwUInt8* rowDst = static_cast<RwUInt8*>(locked.pBits) + y * dstStride;
                for (int x = 0; x < w; ++x)
                {
                    const int off = x * 4;
                    rowDst[off + 0] = rowSrc[off + 2];
                    rowDst[off + 1] = rowSrc[off + 1];
                    rowDst[off + 2] = rowSrc[off + 0];
                    rowDst[off + 3] = rowSrc[off + 3];
                }
            }
            d3dTex->UnlockRect(0);
        }

        RwImageFreePixels(img);
        RwImageDestroy(img);
        return d3dTex;
    }

    IDirect3DTexture9* GetGameRadarSpriteD3DTexture(int spriteId)
    {
        __try
        {
            const int extOff = *reinterpret_cast<int*>(0xB4E9E0);
            if (extOff <= 0)
                return nullptr;

            uintptr_t rwTex = *reinterpret_cast<uintptr_t*>(0xBAA250 + spriteId * 4);
            if (!rwTex)
                return nullptr;

            uintptr_t raster = *reinterpret_cast<uintptr_t*>(rwTex);
            if (!raster)
                return nullptr;

            IDirect3DTexture9* d3dTex = *reinterpret_cast<IDirect3DTexture9**>(raster + extOff);
            return d3dTex;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return nullptr;
        }
    }

    IDirect3DTexture9* GetRadarIconTexture(IDirect3DDevice9* pDevice, int spriteId)
    {
        if (spriteId <= 0 || spriteId >= 64)
            return nullptr;

        // 1. Check custom PNG override in MapaPeM\icons\<id>.png or resource\mapa_pe_m\icons\<id>.png
        if (HasCustomIconsDir() && !g_bCustomIconChecked[spriteId])
        {
            g_bCustomIconChecked[spriteId] = true;
            char relPath[64];
            sprintf_s(relPath, "icons\\%d.png", spriteId);
            std::string fullPath = FindAssetPath(relPath);
            if (!fullPath.empty())
            {
                D3DXCreateTextureFromFileExA(pDevice, fullPath.c_str(),
                    D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0,
                    D3DFMT_FROM_FILE, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE,
                    0, nullptr, nullptr, &g_pCustomIconTextures[spriteId]);
            }
        }
        if (g_pCustomIconTextures[spriteId])
            return g_pCustomIconTextures[spriteId];

        // 2. Check HD Definitive Edition blip.txd (MapaPeM\blip.txd or The-Definitive-UI.SA\blip.txd)
        EnsureBlipTxdLoaded();
        if (g_pBlipTxd)
        {
            if (!g_bDeIconChecked[spriteId])
            {
                g_bDeIconChecked[spriteId] = true;
                char texName[16];
                sprintf_s(texName, "%d", spriteId);
                RwTexture* rwTex = RwTexDictionaryFindNamedTexture(g_pBlipTxd, texName);
                if (rwTex)
                {
                    g_pDeIconTextures[spriteId] = RwTextureToD3D9(pDevice, rwTex);
                }
            }
            if (g_pDeIconTextures[spriteId])
                return g_pDeIconTextures[spriteId];
        }

        // 3. Fallback: Extract D3D9 texture directly from GTA SA's CRadar::RadarBlipSprites
        return GetGameRadarSpriteD3DTexture(spriteId);
    }

    void DrawFilledRect2D(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
    {
        VertexLine2D verts[4] = {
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
        pDevice->SetFVF(FVF_VERTEXLINE2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(VertexLine2D));
    }

    void DrawRectOutline2D(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
    {
        DrawFilledRect2D(pDevice, x, y, w, thickness, color);
        DrawFilledRect2D(pDevice, x, y + h - thickness, w, thickness, color);
        DrawFilledRect2D(pDevice, x, y, thickness, h, color);
        DrawFilledRect2D(pDevice, x + w - thickness, y, thickness, h, color);
    }

    // Draws the custom vector player arrow from mapa_pe_m.lua (black outline + customizable inner color)
    void DrawPlayerDartArrow(IDirect3DDevice9* pDevice, float cx, float cy, float cursorSize, float angleRad, DWORD arrowColor)
    {
        const float cosA = cosf(angleRad);
        const float sinA = sinf(angleRad);

        auto rotPt = [&](float px, float py, float& ox, float& oy) {
            ox = cx + px * cosA - py * sinA;
            oy = cy + px * sinA + py * cosA;
        };

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        pDevice->SetFVF(FVF_VERTEXLINE2D);

        // 1. Black Outline (slightly expanded around all edges)
        const DWORD outlineCol = D3DCOLOR_ARGB(255, 0, 0, 0);
        float tipX, tipY, leftX, leftY, rightX, rightY, backX, backY;
        rotPt(0.0f, -cursorSize * 1.15f, tipX, tipY);
        rotPt(-cursorSize * 0.72f, cursorSize * 0.74f, leftX, leftY);
        rotPt(cursorSize * 0.72f, cursorSize * 0.74f, rightX, rightY);
        rotPt(0.0f, cursorSize * 0.34f, backX, backY);

        VertexLine2D outTris[6] = {
            { tipX, tipY, 0.0f, 1.0f, outlineCol },
            { leftX, leftY, 0.0f, 1.0f, outlineCol },
            { backX, backY, 0.0f, 1.0f, outlineCol },

            { tipX, tipY, 0.0f, 1.0f, outlineCol },
            { backX, backY, 0.0f, 1.0f, outlineCol },
            { rightX, rightY, 0.0f, 1.0f, outlineCol }
        };
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, outTris, sizeof(VertexLine2D));

        // 2. Inner Colored Arrow (exact proportions from mapa_pe_m.lua)
        float tipX2, tipY2, leftX2, leftY2, rightX2, rightY2, backX2, backY2;
        rotPt(0.0f, -cursorSize * 0.90f, tipX2, tipY2);
        rotPt(-cursorSize * 0.54f, cursorSize * 0.54f, leftX2, leftY2);
        rotPt(cursorSize * 0.54f, cursorSize * 0.54f, rightX2, rightY2);
        rotPt(0.0f, cursorSize * 0.18f, backX2, backY2);

        const DWORD solidArrowCol = (arrowColor & 0x00FFFFFF) | 0xFF000000;
        VertexLine2D inTris[6] = {
            { tipX2, tipY2, 0.0f, 1.0f, solidArrowCol },
            { leftX2, leftY2, 0.0f, 1.0f, solidArrowCol },
            { backX2, backY2, 0.0f, 1.0f, solidArrowCol },

            { tipX2, tipY2, 0.0f, 1.0f, solidArrowCol },
            { backX2, backY2, 0.0f, 1.0f, solidArrowCol },
            { rightX2, rightY2, 0.0f, 1.0f, solidArrowCol }
        };
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, inTris, sizeof(VertexLine2D));
    }
}

void EnsureGpsFont(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice)
        return;

    int reqHeight = static_cast<int>(13.0f * uiScale + 0.5f);
    if (reqHeight < 11) reqHeight = 11;

    if (g_pGpsFont && g_gpsFontHeight == reqHeight)
        return;

    if (g_pGpsFont)
    {
        g_pGpsFont->Release();
        g_pGpsFont = nullptr;
    }

    ModuriFont::EnsureInterLoaded();
    g_gpsFontHeight = reqHeight;
    D3DXCreateFontA(pDevice, reqHeight, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
        OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        "Inter", &g_pGpsFont);
    if (!g_pGpsFont)
    {
        D3DXCreateFontA(pDevice, reqHeight, 0, FW_BOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            "Segoe UI", &g_pGpsFont);
    }
}

void DrawGpsDistanceBadge(IDirect3DDevice9* pDevice, float mapLeft, float mapTop, float mapSize, float uiScale, float distMeters)
{
    if (!pDevice || distMeters <= 0.0f)
        return;

    EnsureGpsFont(pDevice, uiScale);
    if (!g_pGpsFont)
        return;

    char distBuf[64];
    if (distMeters >= 1000.0f)
        sprintf_s(distBuf, "GPS: %.1f KM", distMeters / 1000.0f);
    else
        sprintf_s(distBuf, "GPS: %d M", static_cast<int>(distMeters + 0.5f));

    RECT calcRc = { 0, 0, 0, 0 };
    g_pGpsFont->DrawTextA(nullptr, distBuf, -1, &calcRc, DT_CALCRECT, 0);
    const float textW = static_cast<float>(calcRc.right - calcRc.left);
    const float textH = static_cast<float>(calcRc.bottom - calcRc.top);

    const float padX = 7.0f * uiScale;
    const float padY = 3.0f * uiScale;
    const float badgeH = textH + padY * 2.0f;
    const float badgeW = textW + padX * 2.0f + 6.0f * uiScale;
    const float badgeX = mapLeft + mapSize - badgeW - 10.0f * uiScale;
    const float badgeY = mapTop + 10.0f * uiScale;

    // OLED dark background (#0B0B0E at 92% opacity)
    DrawFilledRect2D(pDevice, badgeX, badgeY, badgeW, badgeH, D3DCOLOR_ARGB(235, 11, 11, 14));

    // Subtle emerald border (#34D399 with 25% alpha)
    DrawRectOutline2D(pDevice, badgeX, badgeY, badgeW, badgeH, 1.0f, D3DCOLOR_ARGB(64, 52, 211, 153));

    // Emerald accent indicator bar on the left inner edge
    DrawFilledRect2D(pDevice, badgeX, badgeY + 2.5f * uiScale, 2.5f * uiScale, badgeH - 5.0f * uiScale, D3DCOLOR_ARGB(255, 52, 211, 153));

    // Emerald text label
    RECT rc;
    rc.left = static_cast<LONG>(badgeX + 5.0f * uiScale + padX);
    rc.top = static_cast<LONG>(badgeY + padY);
    rc.right = static_cast<LONG>(rc.left + textW + 4.0f);
    rc.bottom = static_cast<LONG>(rc.top + textH + 4.0f);
    g_pGpsFont->DrawTextA(nullptr, distBuf, -1, &rc, DT_LEFT | DT_NOCLIP, D3DCOLOR_ARGB(255, 52, 211, 153));
}

void MapOverlay::Initialize()
{
}

static IDirect3DStateBlock9* s_pOverlaySB = nullptr;
static IDirect3DDevice9*     s_overlaySbDev = nullptr;

void MapOverlay::OnLostDevice()
{
    if (s_pOverlaySB) { s_pOverlaySB->Release(); s_pOverlaySB = nullptr; }
    s_overlaySbDev = nullptr;
    if (g_pGpsFont)
    {
        g_pGpsFont->Release();
        g_pGpsFont = nullptr;
    }
    g_gpsFontHeight = 0;
}

void MapOverlay::Shutdown()
{
    OnLostDevice();
    g_pTexDevice = nullptr;
    g_prewarmStage = 0;
    g_prewarmIconIdx = 1;
    g_bCustomIconsDirChecked = false;
    g_bHasCustomIconsDir = false;
    if (g_pMapTexture) { g_pMapTexture->Release(); g_pMapTexture = nullptr; }
    if (g_pPlayerTexture) { g_pPlayerTexture->Release(); g_pPlayerTexture = nullptr; }
    if (g_pMarkerTexture) { g_pMarkerTexture->Release(); g_pMarkerTexture = nullptr; }
    for (int i = 0; i < 64; ++i)
    {
        if (g_pCustomIconTextures[i])
        {
            g_pCustomIconTextures[i]->Release();
            g_pCustomIconTextures[i] = nullptr;
        }
        g_bCustomIconChecked[i] = false;
        if (g_pDeIconTextures[i])
        {
            g_pDeIconTextures[i]->Release();
            g_pDeIconTextures[i] = nullptr;
        }
        g_bDeIconChecked[i] = false;
    }
    if (g_pBlipTxd)
    {
        RwTexDictionaryDestroy(g_pBlipTxd);
        g_pBlipTxd = nullptr;
    }
    g_bBlipTxdChecked = false;
}

extern "C" __declspec(dllexport) int Moduri_GetMapStyle()
{
    return Config::GetMapStyle();
}

extern "C" __declspec(dllexport) void Moduri_SetMapStyle(int style)
{
    const int clamped = (style < 0) ? 0 : ((style > 7) ? 7 : style);
    if (Config::s_mapStyle == clamped)
        return;
    Config::s_mapStyle = clamped;
    Config::Save();
    MapOverlay::ReloadMapTexture();
}

void MapOverlay::ReloadMapTexture()
{
    if (g_pMapTexture)
    {
        g_pMapTexture->Release();
        g_pMapTexture = nullptr;
    }

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (pDevice)
    {
        EnsureTextures(pDevice);
    }
}

bool MapOverlay::IsSampInputActive()
{
    return SampUtils::IsInputActive();
}

bool MapOverlay::IsActive()
{
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive)
        return false;

    if (SettingsMenu::IsOpen())
        return SettingsMenu::IsKeepMapOpened();

    if (IsSampInputActive())
        return false;

    const int key = Config::GetMapKey();
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

void MapOverlay::EnsureTextures(IDirect3DDevice9* pDevice)
{
    if (!pDevice)
        return;

    if (g_pTexDevice && g_pTexDevice != pDevice)
        Shutdown();
    g_pTexDevice = pDevice;

    if (!g_pMapTexture)
    {
        const int style = Config::GetMapStyle();
        std::string filename = "map.png";
        if (style == 1) filename = "mapsa.png";
        else if (style == 2) filename = "map3d.png";
        else if (style == 3) filename = "mapaculocatii.png";
        else if (style == 4) filename = "transparentmap.png";
        else if (style == 5) filename = "darktransparentmap.png";
        else if (style == 6) filename = "redesignedmap.png";
        else if (style == 7) filename = "mapwinter.png";

        std::string mapPath = FindAssetPath(filename);
        const bool fallback = mapPath.empty();
        if (fallback)
            mapPath = FindAssetPath("map.png");

        HRESULT hr = mapPath.empty() ? HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) :
            D3DXCreateTextureFromFileExA(pDevice, mapPath.c_str(),
                D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 3, 0,
                D3DFMT_FROM_FILE, D3DPOOL_MANAGED,
                D3DX_FILTER_LINEAR, D3DX_FILTER_LINEAR,
                0, nullptr, nullptr, &g_pMapTexture);
        if (g_pMapTexture)
            g_pMapTexture->PreLoad();
        MapStatus::Asset(mapPath.empty() ? "png-missing" : g_pMapTexture ?
            (fallback ? "fallback-map.png" : "png") : "texture-failed", style,-1,hr);
    }

    if (!g_pPlayerTexture)
    {
        std::string plaPath = FindAssetPath("pla.png");
        if (!plaPath.empty() && SUCCEEDED(D3DXCreateTextureFromFileExA(pDevice, plaPath.c_str(),
                D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0,
                D3DFMT_FROM_FILE, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE,
                0, nullptr, nullptr, &g_pPlayerTexture)) && g_pPlayerTexture)
            g_pPlayerTexture->PreLoad();
    }

    if (!g_pMarkerTexture)
    {
        std::string markerPath = FindAssetPath("marker.png");
        if (!markerPath.empty() && SUCCEEDED(D3DXCreateTextureFromFileExA(pDevice, markerPath.c_str(),
                D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0,
                D3DFMT_FROM_FILE, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE,
                0, nullptr, nullptr, &g_pMarkerTexture)) && g_pMarkerTexture)
            g_pMarkerTexture->PreLoad();
    }
}

void MapOverlay::WorldToScreen(float worldX, float worldY, float mapLeft, float mapTop, float mapSize, float& outScreenX, float& outScreenY)
{
    const float normX = (worldX + 3000.0f) / 6000.0f;
    const float normY = (3000.0f - worldY) / 6000.0f;
    outScreenX = mapLeft + normX * mapSize;
    outScreenY = mapTop + normY * mapSize;
}

void MapOverlay::DrawTexturedQuad(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTex, float x, float y, float w, float h, DWORD color)
{
    Vertex2D vertices[4] = {
        { x,     y,     0.0f, 1.0f, color, 0.0f, 0.0f },
        { x + w, y,     0.0f, 1.0f, color, 1.0f, 0.0f },
        { x,     y + h, 0.0f, 1.0f, color, 0.0f, 1.0f },
        { x + w, y + h, 0.0f, 1.0f, color, 1.0f, 1.0f }
    };

    pDevice->SetTexture(0, pTex);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_VERTEX2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex2D));
}

void MapOverlay::DrawRotatedQuad(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTex, float cx, float cy, float w, float h, float angleRad, DWORD color)
{
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float cosA = cosf(angleRad);
    const float sinA = sinf(angleRad);

    auto rotate = [&](float lx, float ly, float& rx, float& ry) {
        rx = cx + (lx * cosA - ly * sinA);
        ry = cy + (lx * sinA + ly * cosA);
    };

    float x0, y0, x1, y1, x2, y2, x3, y3;
    rotate(-hw, -hh, x0, y0);
    rotate( hw, -hh, x1, y1);
    rotate(-hw,  hh, x2, y2);
    rotate( hw,  hh, x3, y3);

    Vertex2D vertices[4] = {
        { x0, y0, 0.0f, 1.0f, color, 0.0f, 0.0f },
        { x1, y1, 0.0f, 1.0f, color, 1.0f, 0.0f },
        { x2, y2, 0.0f, 1.0f, color, 0.0f, 1.0f },
        { x3, y3, 0.0f, 1.0f, color, 1.0f, 1.0f }
    };

    pDevice->SetTexture(0, pTex);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_VERTEX2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex2D));
}

void MapOverlay::DrawThickLine(IDirect3DDevice9* pDevice, float x0, float y0, float x1, float y1, float width, DWORD color)
{
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.1f) return;

    const float hw = width * 0.5f;
    const float nx = -dy / len * hw;
    const float ny =  dx / len * hw;

    VertexLine2D vertices[4] = {
        { x0 - nx, y0 - ny, 0.0f, 1.0f, color },
        { x0 + nx, y0 + ny, 0.0f, 1.0f, color },
        { x1 - nx, y1 - ny, 0.0f, 1.0f, color },
        { x1 + nx, y1 + ny, 0.0f, 1.0f, color }
    };

    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_VERTEXLINE2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(VertexLine2D));
}

void MapOverlay::Render()
{
    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!pDevice)
        return;
    HWND hwnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if ((hwnd && IsIconic(hwnd)) || pDevice->TestCooperativeLevel() != D3D_OK)
        return;

    // If GTA/SA-MP recreated or wrapped the D3D9 device since initial load, drop stale
    // textures immediately so prewarm runs on the active in-game device BEFORE M is pressed.
    if (g_pTexDevice && g_pTexDevice != pDevice)
        Shutdown();

    if (pDevice != g_pLastSeenDevice)
    {
        g_pLastSeenDevice = pDevice;
        g_stableDevFrames = 0;
    }
    else if (g_stableDevFrames < 30)
    {
        ++g_stableDevFrames;
    }

    // Prewarm map PNG, VRAM upload, state block, GPS font, and blip icons quietly over early frames
    // once the in-game device has settled (avoids redundant startup decodes during device swaps).
    if (g_prewarmStage < 4 && g_stableDevFrames >= 15 && !FrontEndMenuManager.m_bMenuActive && FindPlayerPed(0) != nullptr)
    {
        if (g_prewarmStage == 0)
        {
            EnsureTextures(pDevice);
            g_prewarmStage = 1;
        }
        else if (g_prewarmStage == 1)
        {
            EnsureBlipTxdLoaded();
            if (!s_pOverlaySB)
            {
                if (SUCCEEDED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pOverlaySB)) && s_pOverlaySB)
                    s_overlaySbDev = pDevice;
            }
            D3DVIEWPORT9 vp{};
            if (SUCCEEDED(pDevice->GetViewport(&vp)) && vp.Width > 0)
                EnsureGpsFont(pDevice, static_cast<float>(vp.Width) / 1920.0f);
            g_prewarmStage = 2;
        }
        else if (g_prewarmStage == 2)
        {
            int converted = 0;
            while (g_prewarmIconIdx < 64 && converted < 8)
            {
                if (IDirect3DTexture9* tex = GetRadarIconTexture(pDevice, g_prewarmIconIdx++))
                    tex->PreLoad();
                ++converted;
            }
            if (g_prewarmIconIdx >= 64)
                g_prewarmStage = 3;
        }
        else if (g_prewarmStage == 3)
        {
            // Force driver to commit the managed map texture to VRAM & JIT fixed-function FVF state
            // via an invisible 1x1 alpha=0 quad, restoring all D3D9 + RenderWare state cleanly.
            if (g_pMapTexture && s_pOverlaySB && s_overlaySbDev == pDevice)
            {
                s_pOverlaySB->Capture();
                pDevice->SetPixelShader(nullptr);
                pDevice->SetVertexShader(nullptr);
                pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
                pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
                pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
                pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
                pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
                pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
                pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
                DrawTexturedQuad(pDevice, g_pMapTexture, 0.0f, 0.0f, 1.0f, 1.0f, D3DCOLOR_ARGB(0, 255, 255, 255));
                s_pOverlaySB->Apply();
                *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
                *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            }
            g_prewarmStage = 4;
        }
    }

    if (!IsActive())
        return;
    if (!g_loggedActive)
    {
        g_loggedActive = true;
        MapStatus::Stage("active");
    }

    EnsureTextures(pDevice);

    if (s_pOverlaySB && s_overlaySbDev != pDevice)
    {
        s_pOverlaySB->Release();
        s_pOverlaySB = nullptr;
        s_overlaySbDev = nullptr;
    }
    if (!s_pOverlaySB)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pOverlaySB)) || !s_pOverlaySB)
            return;
        s_overlaySbDev = pDevice;
    }
    s_pOverlaySB->Capture();

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = screenW / 1920.0f;

    const float size = screenH * (Config::GetMapSizePercent() / 100.0f);
    const float mapLeft = (screenW - size) * 0.5f;
    const float mapTop = (screenH - size) * 0.5f;

    // Clean 2D state setup
    pDevice->SetPixelShader(nullptr);
    pDevice->SetVertexShader(nullptr);
    pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
        D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    pDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);

    // 1. Draw map background image (no dimming around map)
    const DWORD mapColor = D3DCOLOR_ARGB(Config::GetMapOpacity(), 255, 255, 255);
    if (g_pMapTexture)
        DrawTexturedQuad(pDevice, g_pMapTexture, mapLeft, mapTop, size, size, mapColor);

    // 2. Draw active SA-MP Gang Zones / Turfs (e.g. /turfs or Hunger Games zones)
    {
        std::vector<SampGangZoneInfo> zones;
        SampUtils::GetGangZones(zones);
        const bool flashPhase = ((GetTickCount() / 250) % 2) == 0;

        for (const auto& z : zones)
        {
            float sx0, sy0, sx1, sy1;
            WorldToScreen(z.minX, z.maxY, mapLeft, mapTop, size, sx0, sy0);
            WorldToScreen(z.maxX, z.minY, mapLeft, mapTop, size, sx1, sy1);

            if (sx0 < mapLeft) sx0 = mapLeft;
            if (sy0 < mapTop) sy0 = mapTop;
            if (sx1 > mapLeft + size) sx1 = mapLeft + size;
            if (sy1 > mapTop + size) sy1 = mapTop + size;

            if (sx1 <= sx0 || sy1 <= sy0)
                continue;

            const DWORD rawCol = (z.altColor != z.color && flashPhase) ? z.altColor : z.color;
            int r = rawCol & 0xFF;
            int g = (rawCol >> 8) & 0xFF;
            int b = (rawCol >> 16) & 0xFF;
            int a = (rawCol >> 24) & 0xFF;
            if (a <= 0)
                continue;

            // Boost brightness by 1.3x for clear visibility on map (matching mapa_pe_m.lua)
            r = static_cast<int>(r * 1.3f); if (r > 255) r = 255;
            g = static_cast<int>(g * 1.3f); if (g > 255) g = 255;
            b = static_cast<int>(b * 1.3f); if (b > 255) b = 255;

            int fillA = static_cast<int>(a * 0.9f);
            if (fillA < 150) fillA = 150;
            if (fillA > 230) fillA = 230;

            DrawFilledRect2D(pDevice, sx0, sy0, sx1 - sx0, sy1 - sy0, D3DCOLOR_ARGB(fillA, r, g, b));
            DrawRectOutline2D(pDevice, sx0, sy0, sx1 - sx0, sy1 - sy0, 1.0f, D3DCOLOR_ARGB(255, r, g, b));
        }
    }

    // 3. Draw border around map
    const DWORD borderColor = D3DCOLOR_ARGB(230, 20, 20, 20);
    const float borderThickness = 3.0f;
    DrawThickLine(pDevice, mapLeft, mapTop, mapLeft + size, mapTop, borderThickness, borderColor);
    DrawThickLine(pDevice, mapLeft + size, mapTop, mapLeft + size, mapTop + size, borderThickness, borderColor);
    DrawThickLine(pDevice, mapLeft + size, mapTop + size, mapLeft, mapTop + size, borderThickness, borderColor);
    DrawThickLine(pDevice, mapLeft, mapTop + size, mapLeft, mapTop, borderThickness, borderColor);

    // 4. GPS Route (if destination active)
    CVector destPos{};
    float routeDistanceMeters = 0.0f;
    const bool hasDest = GpsPath::GetActiveDestination(destPos);
    if (hasDest)
    {
        std::vector<CVector> route;
        if (GpsPath::BuildRoute(destPos, route, &routeDistanceMeters) && route.size() >= 2)
        {
            const float lineWidth = Config::GetGpsLineWidth() * uiScale;
            const DWORD lineColor = Config::GetGpsLineColor();

            for (size_t i = 1; i < route.size(); ++i)
            {
                float x0, y0, x1, y1;
                WorldToScreen(route[i - 1].x, route[i - 1].y, mapLeft, mapTop, size, x0, y0);
                WorldToScreen(route[i].x, route[i].y, mapLeft, mapTop, size, x1, y1);
                DrawThickLine(pDevice, x0, y0, x1, y1, lineWidth, lineColor);
            }
        }
        else if (routeDistanceMeters <= 0.0f)
        {
            routeDistanceMeters = GpsPath::GetLastRouteDistance();
        }
    }

    // Calculate Player Position & Cursor Size BEFORE icons so icons can apply proximity transparency
    CPed* player = FindPlayerPed(0);
    float pScreenX = 0.0f, pScreenY = 0.0f;
    const float cursorSize = (14.0f + (Config::GetMapSizePercent() - 60.0f) * 0.2f) * uiScale;
    if (player)
    {
        const CVector playerPos = FindPlayerCoors(0);
        WorldToScreen(playerPos.x, playerPos.y, mapLeft, mapTop, size, pScreenX, pScreenY);
    }

    // 5. Draw Map Icons / Radar Blips (drawn BEFORE the player arrow so the arrow is always on top!)
    if (CRadar::ms_RadarTrace)
    {
        const float iconHalfSz = 11.5f * uiScale; // 23x23 at 1080p
        const float sqHalfSz = 5.5f * uiScale;
        const float proxRadius = cursorSize + iconHalfSz + 6.0f * uiScale;

        struct DrawnPos { float x, y; unsigned char spriteId; };
        std::vector<DrawnPos> drawnPositions;
        drawnPositions.reserve(64);

        // Pass 0: colored square markers (spriteId == 0)
        // Pass 1: icon sprites (spriteId 1..63) drawn on top of square markers
        for (int pass = 0; pass < 2; ++pass)
        {
            for (unsigned int i = 0; i < MAX_RADAR_TRACES; ++i)
            {
                const tRadarTrace& trace = CRadar::ms_RadarTrace[i];
                if (!trace.m_bInUse)
                    continue;
                if (trace.m_nBlipDisplay != BLIP_DISPLAY_BLIP_ONLY && trace.m_nBlipDisplay != BLIP_DISPLAY_BOTH)
                    continue;
                if (trace.m_nBlipType == BLIP_CONTACTPOINT && CTheScripts::IsPlayerOnAMission())
                    continue;

                const unsigned char spriteId = trace.m_nRadarSprite;
                // Exclude internal player arrow, map-here, north, runway, light, and waypoint
                if (spriteId == RADAR_SPRITE_CENTRE || spriteId == RADAR_SPRITE_MAP_HERE ||
                    spriteId == RADAR_SPRITE_NORTH || spriteId == RADAR_SPRITE_WAYPOINT ||
                    spriteId == RADAR_SPRITE_LIGHT || spriteId == RADAR_SPRITE_RUNWAY || spriteId > 63)
                    continue;

                if (pass == 0 && spriteId != RADAR_SPRITE_NONE)
                    continue;
                if (pass == 1 && spriteId == RADAR_SPRITE_NONE)
                    continue;

                // On the full map (matching The-Definitive-UI Pause Map & mapa_pe_m.lua),
                // spriteId == 0 squares are only drawn for coord/checkpoint blips (server map icons, jobs),
                // never for streamed vehicles (BLIP_CAR) or peds/objects which cause stray grey squares.
                if (spriteId == RADAR_SPRITE_NONE)
                {
                    if (trace.m_nBlipType != BLIP_COORD && trace.m_nBlipType != BLIP_CONTACTPOINT)
                        continue;
                    if (hasDest && trace.m_nColour == 1005)
                        continue;
                }

                float bx = 0.0f, by = 0.0f;
                bool validPos = false;
                if (trace.m_nBlipType == BLIP_CAR && trace.m_nEntityHandle)
                {
                    if (CVehicle* veh = CPools::GetVehicle(trace.m_nEntityHandle))
                    {
                        const CVector& vpos = veh->GetPosition();
                        bx = vpos.x; by = vpos.y;
                        validPos = true;
                    }
                }
                else if (trace.m_nBlipType == BLIP_CHAR && trace.m_nEntityHandle)
                {
                    if (CPed* ped = CPools::GetPed(trace.m_nEntityHandle))
                    {
                        const CVector& ppos = ped->GetPosition();
                        bx = ppos.x; by = ppos.y;
                        validPos = true;
                    }
                }
                else
                {
                    CVector pos = trace.m_vecPos;
                    if (trace.m_pEntryExit)
                        trace.m_pEntryExit->GetPositionRelativeToOutsideWorld(pos);
                    bx = pos.x; by = pos.y;
                    validPos = true;
                }

                if (!validPos || (bx == 0.0f && by == 0.0f) || fabsf(bx) > 3500.0f || fabsf(by) > 3500.0f)
                    continue;

                bool duplicate = false;
                for (const auto& dp : drawnPositions)
                {
                    if (dp.spriteId == spriteId && fabsf(dp.x - bx) < 3.0f && fabsf(dp.y - by) < 3.0f)
                    {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate)
                    continue;

                float ix, iy;
                WorldToScreen(bx, by, mapLeft, mapTop, size, ix, iy);
                if (ix < mapLeft - iconHalfSz || ix > mapLeft + size + iconHalfSz ||
                    iy < mapTop - iconHalfSz || iy > mapTop + size + iconHalfSz)
                    continue;

                // Proximity transparency when player arrow is at the same spot (fades down to 40% alpha)
                float iconAlpha = 1.0f;
                if (player)
                {
                    const float dx = ix - pScreenX;
                    const float dy = iy - pScreenY;
                    const float distSq = dx * dx + dy * dy;
                    if (distSq < proxRadius * proxRadius)
                    {
                        const float dist = sqrtf(distSq);
                        iconAlpha = 0.40f + 0.60f * (dist / proxRadius);
                    }
                }

                if (spriteId == RADAR_SPRITE_NONE)
                {
                    int r = 255, g = 255, b = 255, baseA = 255;
                    if (trace.m_nColour == 1005)
                    {
                        r = 235; g = 30; b = 30; baseA = 255;
                    }
                    else if (trace.m_nColour == 1006)
                    {
                        r = 255; g = 215; b = 0; baseA = 255;
                    }
                    else
                    {
                        const unsigned int rgba = CRadar::GetRadarTraceColour(trace.m_nColour, trace.m_bBright, trace.m_bFriendly);
                        r = (rgba >> 24) & 0xFF;
                        g = (rgba >> 16) & 0xFF;
                        b = (rgba >> 8) & 0xFF;
                        baseA = rgba & 0xFF;
                    }

                    if (baseA <= 0)
                        continue;

                    drawnPositions.push_back({ bx, by, spriteId });
                    const int finalA = static_cast<int>(baseA * iconAlpha + 0.5f);

                    DrawFilledRect2D(pDevice, ix - sqHalfSz, iy - sqHalfSz, sqHalfSz * 2.0f, sqHalfSz * 2.0f,
                                     D3DCOLOR_ARGB(finalA, r, g, b));
                    DrawRectOutline2D(pDevice, ix - sqHalfSz, iy - sqHalfSz, sqHalfSz * 2.0f, sqHalfSz * 2.0f,
                                      1.0f, D3DCOLOR_ARGB(finalA, 0, 0, 0));
                }
                else
                {
                    IDirect3DTexture9* pIconTex = GetRadarIconTexture(pDevice, spriteId);
                    if (pIconTex)
                    {
                        drawnPositions.push_back({ bx, by, spriteId });
                        const int alphaByte = static_cast<int>(iconAlpha * 255.0f + 0.5f);
                        DrawTexturedQuad(pDevice, pIconTex, ix - iconHalfSz, iy - iconHalfSz,
                                         iconHalfSz * 2.0f, iconHalfSz * 2.0f,
                                         D3DCOLOR_ARGB(alphaByte, 255, 255, 255));
                    }
                }
            }
        }
    }

    // Draw destination marker (with proximity transparency if player is on top of it)
    if (hasDest)
    {
        float destScreenX, destScreenY;
        WorldToScreen(destPos.x, destPos.y, mapLeft, mapTop, size, destScreenX, destScreenY);
        const float markerSize = 24.0f * uiScale;
        float destAlpha = 1.0f;
        if (player)
        {
            const float dx = destScreenX - pScreenX;
            const float dy = destScreenY - pScreenY;
            const float proxR = cursorSize + markerSize * 0.5f + 6.0f * uiScale;
            if (dx * dx + dy * dy < proxR * proxR)
            {
                destAlpha = 0.40f + 0.60f * (sqrtf(dx * dx + dy * dy) / proxR);
            }
        }
        const int destAlphaByte = static_cast<int>(destAlpha * 255.0f + 0.5f);
        if (g_pMarkerTexture)
            DrawRotatedQuad(pDevice, g_pMarkerTexture, destScreenX, destScreenY, markerSize, markerSize, 0.0f, D3DCOLOR_ARGB(destAlphaByte, 255, 50, 50));
        else
            DrawThickLine(pDevice, destScreenX - 6.0f, destScreenY, destScreenX + 6.0f, destScreenY, 4.0f, D3DCOLOR_ARGB(destAlphaByte, 255, 50, 50));
    }

    // 6. Draw Player Position & Heading LAST (always on top of all icons & markers!)
    if (player)
    {
        const float headingRad = -FindPlayerHeading(0);
        if (Config::GetPlayerIconType() == 0)
        {
            IDirect3DTexture9* pPlayerTex = GetRadarIconTexture(pDevice, RADAR_SPRITE_CENTRE);
            if (!pPlayerTex)
                pPlayerTex = g_pPlayerTexture;

            if (pPlayerTex)
            {
                const float radarPlayerSz = cursorSize * 1.25f;
                DrawRotatedQuad(pDevice, pPlayerTex, pScreenX, pScreenY, radarPlayerSz, radarPlayerSz, headingRad, D3DCOLOR_ARGB(255, 255, 255, 255));
            }
            else
            {
                DrawPlayerDartArrow(pDevice, pScreenX, pScreenY, cursorSize, headingRad, D3DCOLOR_ARGB(255, 255, 255, 255));
            }
        }
        else
        {
            DrawPlayerDartArrow(pDevice, pScreenX, pScreenY, cursorSize, headingRad, Config::GetArrowColor());
        }
    }

    // 7. Draw GPS Distance Badge (top-right of map)
    if (hasDest && Config::ShowGpsDistance() && routeDistanceMeters > 0.0f)
    {
        DrawGpsDistanceBadge(pDevice, mapLeft, mapTop, size, uiScale, routeDistanceMeters);
    }

    // Restore full Direct3D 9 state
    s_pOverlaySB->Apply();
    pDevice->SetTransform(D3DTS_WORLD, &matWorld);
    pDevice->SetTransform(D3DTS_VIEW, &matView);
    pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
    pDevice->SetViewport(&vp);

    // Invalidate RenderWare shader & texture cache
    *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
}
