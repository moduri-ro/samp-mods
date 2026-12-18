/*****************************************************************************
 *
 *  PROJECT:     The-Definitive-UI
 *  FILE:        source/Radar/mapmanager/BlipManager.cpp
 *  PURPOSE:     Radar blips - stock sprite textures and overlay drawing
 *
 *****************************************************************************/

#include "BlipManager.h"
#include "MapChunkManager.h"
#include "Radar.h"
#include "Config.h"
#include "ModPaths.h"
#include "CFileLoader.h"
#include "CRadar.h"
#include "CSprite2d.h"
#include "RenderWare.h"
#include "RadarGeometry.h"
#include "MathUtils.h"
#include "GameState.h"
#include "draw/DxDrawPrimitives.h"
#include "CPlayerPed.h"
#include "CTheScripts.h"
#include "CPools.h"
#include "CObject.h"
#include "CEntryExit.h"
#include "CVehicle.h"
#include "common.h"
#include "CMenuManager.h"
#include <d3dx9.h>
#include <cstring>
#include <cstdio>
#include <cmath>

namespace
{
    bool PointInTriangle2D(float px, float py,
                           float ax, float ay,
                           float bx, float by,
                           float cx, float cy)
    {
        auto edge = [](float x1, float y1, float x2, float y2, float qx, float qy) {
            return (qx - x2) * (y1 - y2) - (x1 - x2) * (qy - y2);
        };
        const float d1 = edge(ax, ay, bx, by, px, py);
        const float d2 = edge(bx, by, cx, cy, px, py);
        const float d3 = edge(cx, cy, ax, ay, px, py);
        const bool hasNeg = (d1 < 0.0f) || (d2 < 0.0f) || (d3 < 0.0f);
        const bool hasPos = (d1 > 0.0f) || (d2 > 0.0f) || (d3 > 0.0f);
        return !(hasNeg && hasPos);
    }

    // Synthesizes the exact SixHUD (GTA6HUD.asi) player indicator badge at 128x128 with 4x4 SSAA:
    //   Outer ring: #060707 (r = 1.000), inner disc: #141415 (r = 0.939),
    //   White dart: #FCFCFC — Tip (0, -0.647), Wings (+/-0.655, +0.553), Notch (0, +0.223).
    LPDIRECT3DTEXTURE9 CreateGta6PlayerCentreTexture(LPDIRECT3DDEVICE9 pDevice)
    {
        if (!pDevice)
            return nullptr;

        constexpr int kSize = 128;
        LPDIRECT3DTEXTURE9 tex = nullptr;
        if (FAILED(pDevice->CreateTexture(kSize, kSize, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex)
            return nullptr;

        D3DLOCKED_RECT locked{};
        if (FAILED(tex->LockRect(0, &locked, nullptr, 0)))
        {
            tex->Release();
            return nullptr;
        }

        const float half = static_cast<float>(kSize) * 0.5f;
        const float radius = 50.0f;
        constexpr int kSub = 4;
        constexpr float kInvSub = 1.0f / static_cast<float>(kSub);
        constexpr float kInvSamples = 1.0f / static_cast<float>(kSub * kSub);

        for (int y = 0; y < kSize; ++y)
        {
            DWORD* row = reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(locked.pBits) + y * locked.Pitch);
            for (int x = 0; x < kSize; ++x)
            {
                float sumR = 0.0f, sumG = 0.0f, sumB = 0.0f, sumA = 0.0f;

                for (int sy = 0; sy < kSub; ++sy)
                {
                    const float ny = (static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * kInvSub - half) / radius;
                    for (int sx = 0; sx < kSub; ++sx)
                    {
                        const float nx = (static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * kInvSub - half) / radius;
                        const float distSq = nx * nx + ny * ny;
                        if (distSq > 1.0f)
                            continue;

                        float sr = 0.0f, sg = 0.0f, sb = 0.0f;
                        if (distSq > 0.939f * 0.939f)
                        {
                            sr = 6.0f; sg = 7.0f; sb = 7.0f;
                        }
                        else if (PointInTriangle2D(nx, ny, 0.0f, -0.647f,  0.655f, 0.553f, 0.0f, 0.223f) ||
                                 PointInTriangle2D(nx, ny, 0.0f, -0.647f,  0.0f,   0.223f, -0.655f, 0.553f))
                        {
                            sr = 252.0f; sg = 252.0f; sb = 252.0f;
                        }
                        else
                        {
                            sr = 20.0f; sg = 20.0f; sb = 21.0f;
                        }
                        sumR += sr;
                        sumG += sg;
                        sumB += sb;
                        sumA += 1.0f;
                    }
                }

                if (sumA <= 0.0f)
                {
                    row[x] = 0x00000000;
                }
                else
                {
                    const BYTE outR = static_cast<BYTE>(sumR / sumA + 0.5f);
                    const BYTE outG = static_cast<BYTE>(sumG / sumA + 0.5f);
                    const BYTE outB = static_cast<BYTE>(sumB / sumA + 0.5f);
                    const BYTE outA = static_cast<BYTE>(sumA * kInvSamples * 255.0f + 0.5f);
                    row[x] = D3DCOLOR_ARGB(outA, outR, outG, outB);
                }
            }
        }

        tex->UnlockRect(0);
        return tex;
    }

    LPDIRECT3DTEXTURE9 RwTextureToD3D9(LPDIRECT3DDEVICE9 pDevice, RwTexture* rwTex)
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

        LPDIRECT3DTEXTURE9 d3dTex = nullptr;
        if (FAILED(pDevice->CreateTexture((UINT)w, (UINT)h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &d3dTex, nullptr))
            || !d3dTex)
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

    static RwTexDictionary* s_deTxd = nullptr;
    static bool             s_deTxdAttempted = false;
    static int              s_deSwapDepth = 0;
    static bool             s_deSwapped = false;
    static RwTexture*       s_savedSprites[BlipManager::MAX_BLIP_ID + 1]{};
    static bool             s_replacedSprites[BlipManager::MAX_BLIP_ID + 1]{};

    struct CachedBlipPixels
    {
        int w = 0;
        int h = 0;
        std::vector<uint32_t> bgra;
    };
    static LPDIRECT3DDEVICE9 s_cachedBlipDevice = nullptr;
    static CachedBlipPixels s_cachedPixels[BlipManager::MAX_BLIP_ID + 1];
    static bool s_cachedSpriteDeIcons = true;
    static bool s_cachedSpriteGta6Centre = false;
    static bool s_cachedPixelsValid = false;

    static LPDIRECT3DTEXTURE9 UploadBgraTexture(LPDIRECT3DDEVICE9 pDevice, int w, int h, const std::vector<uint32_t>& bgra)
    {
        if (!pDevice || w <= 0 || h <= 0 || bgra.size() != static_cast<size_t>(w) * static_cast<size_t>(h))
            return nullptr;
        LPDIRECT3DTEXTURE9 d3dTex = nullptr;
        if (FAILED(pDevice->CreateTexture(static_cast<UINT>(w), static_cast<UINT>(h), 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &d3dTex, nullptr)) || !d3dTex)
            return nullptr;
        D3DLOCKED_RECT locked{};
        if (SUCCEEDED(d3dTex->LockRect(0, &locked, nullptr, 0)))
        {
            for (int y = 0; y < h; ++y)
                memcpy(static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch,
                       bgra.data() + static_cast<size_t>(y) * static_cast<size_t>(w),
                       static_cast<size_t>(w) * 4);
            d3dTex->UnlockRect(0);
        }
        return d3dTex;
    }

    static bool ExtractRwTextureBgra(RwTexture* rwTex, CachedBlipPixels& out)
    {
        if (!rwTex) return false;
        RwRaster* raster = RwTextureGetRaster(rwTex);
        if (!raster) return false;
        const int w = RwRasterGetWidth(raster);
        const int h = RwRasterGetHeight(raster);
        if (w <= 0 || h <= 0) return false;
        RwImage* img = RwImageCreate(w, h, 32);
        if (!img) return false;
        if (!RwImageAllocatePixels(img)) { RwImageDestroy(img); return false; }
        if (!RwImageSetFromRaster(img, raster)) { RwImageFreePixels(img); RwImageDestroy(img); return false; }
        out.w = w;
        out.h = h;
        out.bgra.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
        RwUInt8* src = RwImageGetPixels(img);
        const int srcStride = RwImageGetStride(img);
        for (int y = 0; y < h; ++y)
        {
            RwUInt8* row = src + y * srcStride;
            for (int x = 0; x < w; ++x)
            {
                const int off = x * 4;
                out.bgra[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
                    (static_cast<uint32_t>(row[off + 3]) << 24) |
                    (static_cast<uint32_t>(row[off + 0]) << 16) |
                    (static_cast<uint32_t>(row[off + 1]) << 8)  |
                    static_cast<uint32_t>(row[off + 2]);
            }
        }
        RwImageFreePixels(img);
        RwImageDestroy(img);
        return true;
    }

    static RwTexDictionary* EnsureDeTxd()
    {
        if (!s_deTxd && !s_deTxdAttempted)
        {
            s_deTxdAttempted = true;
            char path[MAX_PATH]{};
            if (ModPaths::BuildModPath(path, sizeof(path), "blip.txd") && GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
            {
                s_deTxd = CFileLoader::LoadTexDictionary(path);
            }
            if (!s_deTxd)
            {
                s_deTxd = CFileLoader::LoadTexDictionary(PLUGIN_PATH(Radar::Path::BlipTxd));
            }
            if (!s_deTxd)
            {
                s_deTxd = CFileLoader::LoadTexDictionary(PLUGIN_PATH(Radar::Path::FallbackBlipTxd));
            }
        }
        return s_deTxd;
    }
}

BlipManager::BlipManager(LPDIRECT3DDEVICE9 pDevice)
    : m_pDevice(pDevice)
    , m_pAuxTxd(nullptr)
    , m_bInitialized(false)
    , m_spriteTexDeIcons(false)
    , m_spriteTexGta6Centre(false)
{
    ZeroMemory(m_stockTextures, sizeof(m_stockTextures));
    ZeroMemory(m_auxTextures, sizeof(m_auxTextures));
}

BlipManager::~BlipManager()
{
    Shutdown();
}

bool BlipManager::Initialize()
{
    if (m_bInitialized)
        return true;

    StockRadarDraw::EnsureHooksInstalled();

    if (!m_pAuxTxd)
        m_pAuxTxd = EnsureDeTxd();

    // Restore fresh D3D9 textures from CPU pixel cache after Alt+Tab (D3D9 Reset)
    // so we neither re-lock RW rasters nor retain pre-Reset texture handles.
    const bool deIcons = RadarConfig::GetDeIcons();
    const bool gta6Centre = RadarConfig::IsGta6Shape();
    if (s_cachedPixelsValid && s_cachedBlipDevice == m_pDevice &&
        s_cachedSpriteDeIcons == deIcons && s_cachedSpriteGta6Centre == gta6Centre)
    {
        m_spriteTexDeIcons = deIcons;
        m_spriteTexGta6Centre = gta6Centre;
        for (int i = 0; i <= MAX_BLIP_ID; ++i)
        {
            if (s_cachedPixels[i].w > 0 && s_cachedPixels[i].h > 0)
                m_stockTextures[i] = UploadBgraTexture(m_pDevice, s_cachedPixels[i].w, s_cachedPixels[i].h, s_cachedPixels[i].bgra);
        }
    }
    else
    {
        EnsureStockTexturesLoaded();
    }

    m_bInitialized = true;
    return true;
}

void BlipManager::DestroySharedCache()
{
    for (int i = 0; i <= MAX_BLIP_ID; ++i)
    {
        s_cachedPixels[i].w = 0;
        s_cachedPixels[i].h = 0;
        s_cachedPixels[i].bgra.clear();
    }
    s_cachedPixelsValid = false;
    s_cachedBlipDevice = nullptr;
}

void BlipManager::Shutdown()
{
    for (int i = 0; i <= MAX_BLIP_ID; ++i)
    {
        if (m_stockTextures[i])
        {
            m_stockTextures[i]->Release();
            m_stockTextures[i] = nullptr;
        }
    }

    for (auto*& tex : m_auxTextures)
    {
        if (tex)
        {
            tex->Release();
            tex = nullptr;
        }
    }

    PopDeIcons();

    if (m_pAuxTxd)
    {
        if (s_deTxd == m_pAuxTxd)
            s_deTxd = nullptr;
        RwTexDictionaryDestroy(m_pAuxTxd);
        m_pAuxTxd = nullptr;
    }
    s_deTxdAttempted = false;

    m_bInitialized = false;
}

void BlipManager::EnsureStockTexturesLoaded()
{
    if (!m_pDevice || !CRadar::RadarBlipSprites)
        return;
    PushDeIcons();
    const bool deIcons = RadarConfig::GetDeIcons();
    s_cachedBlipDevice = m_pDevice;
    s_cachedSpriteDeIcons = deIcons;
    s_cachedSpriteGta6Centre = RadarConfig::IsGta6Shape();
    for (int i = 0; i <= MAX_BLIP_ID; ++i)
    {
        if (i == RADAR_SPRITE_LIGHT || i == RADAR_SPRITE_RUNWAY)
            continue;
        if (!m_stockTextures[i])
            GetOwnedSpriteTexture(i);
        if (i == RADAR_SPRITE_CENTRE && s_cachedSpriteGta6Centre)
        {
            // Upload directly from GTA6 centre generator on restore; mark w=0 so GetOwnedSpriteTexture handles it.
            s_cachedPixels[i].w = 0;
            s_cachedPixels[i].h = 0;
            s_cachedPixels[i].bgra.clear();
            continue;
        }
        RwTexture* rwTex = CRadar::RadarBlipSprites ? CRadar::RadarBlipSprites[i].m_pTexture : nullptr;
        if (!rwTex && deIcons && m_pAuxTxd)
        {
            char texName[16];
            sprintf_s(texName, "%d", i);
            rwTex = RwTexDictionaryFindNamedTexture(m_pAuxTxd, texName);
        }
        ExtractRwTextureBgra(rwTex, s_cachedPixels[i]);
    }
    s_cachedPixelsValid = true;
    PopDeIcons();
}

LPDIRECT3DTEXTURE9 BlipManager::ConvertRwTexture(RwTexture* rwTex)
{
    return RwTextureToD3D9(m_pDevice, rwTex);
}

LPDIRECT3DTEXTURE9 BlipManager::GetStockSpriteTexture(int spriteId)
{
    (void)spriteId;
    return nullptr;
}

LPDIRECT3DTEXTURE9 BlipManager::GetOwnedSpriteTexture(int spriteId)
{
    if (spriteId == RADAR_SPRITE_LIGHT || spriteId == RADAR_SPRITE_RUNWAY)
        return nullptr;
    if (spriteId < 0 || spriteId > MAX_BLIP_ID || !m_pDevice)
        return nullptr;

    // Match orbit path: use whatever CRadar sprites currently point at
    // (PushDeIcons swaps DE txd in; off = stock game textures).
    const bool deIcons = RadarConfig::GetDeIcons();
    if (m_spriteTexDeIcons != deIcons)
    {
        for (int i = 0; i <= MAX_BLIP_ID; ++i)
        {
            if (m_stockTextures[i])
            {
                m_stockTextures[i]->Release();
                m_stockTextures[i] = nullptr;
            }
        }
        m_spriteTexDeIcons = deIcons;
    }

    const bool useGta6Centre = RadarConfig::IsGta6Shape();
    if (spriteId == RADAR_SPRITE_CENTRE && m_spriteTexGta6Centre != useGta6Centre)
    {
        if (m_stockTextures[RADAR_SPRITE_CENTRE])
        {
            m_stockTextures[RADAR_SPRITE_CENTRE]->Release();
            m_stockTextures[RADAR_SPRITE_CENTRE] = nullptr;
        }
        m_spriteTexGta6Centre = useGta6Centre;
    }

    if (m_stockTextures[spriteId])
        return m_stockTextures[spriteId];

    if (spriteId == RADAR_SPRITE_CENTRE && useGta6Centre)
    {
        m_stockTextures[spriteId] = CreateGta6PlayerCentreTexture(m_pDevice);
        if (m_stockTextures[spriteId])
            return m_stockTextures[spriteId];
    }

    RwTexture* rwTex = nullptr;
    if (CRadar::RadarBlipSprites)
        rwTex = CRadar::RadarBlipSprites[spriteId].m_pTexture;

    // Fallback: DE txd by numeric name if sprite slot empty.
    if (!rwTex && deIcons && m_pAuxTxd)
    {
        char texName[16];
        sprintf_s(texName, "%d", spriteId);
        rwTex = RwTexDictionaryFindNamedTexture(m_pAuxTxd, texName);
    }

    if (!rwTex)
        return nullptr;
    m_stockTextures[spriteId] = ConvertRwTexture(rwTex);
    return m_stockTextures[spriteId];
}

LPDIRECT3DTEXTURE9 BlipManager::LoadAuxTextureFromTxd(const char* texName)
{
    if (!m_pDevice || !m_pAuxTxd || !texName)
        return nullptr;

    RwTexture* rwTex = RwTexDictionaryFindNamedTexture(m_pAuxTxd, texName);
    if (!rwTex)
        return nullptr;

    if (strcmp(texName, "line") == 0 || strcmp(texName, "radarLine") == 0)
    {
        if (!m_auxTextures[0])
            m_auxTextures[0] = ConvertRwTexture(rwTex);
        return m_auxTextures[0];
    }

    if (strcmp(texName, "radarRingPlane") == 0 || strcmp(texName, "RingPlane") == 0)
    {
        if (!m_auxTextures[2])
            m_auxTextures[2] = ConvertRwTexture(rwTex);
        return m_auxTextures[2];
    }

    return ConvertRwTexture(rwTex);
}

void BlipManager::DrawStockOverlay(const StockRadarPlane& plane, bool gangZones)
{
    StockRadarDraw::SetPlane(plane);
    StockRadarDraw::Begin();
    StockRadarDraw::Draw(gangZones, false);
    StockRadarDraw::End();
}

namespace
{
    bool GetTraceWorldPos(const tRadarTrace& trace, CVector& out)
    {
        if (trace.m_nBlipType == BLIP_CHAR && trace.m_nEntityHandle)
        {
            if (CPed* ped = CPools::GetPed(static_cast<int>(trace.m_nEntityHandle)))
            {
                out = ped->GetPosition();
                return true;
            }
        }
        if (trace.m_nBlipType == BLIP_CAR && trace.m_nEntityHandle)
        {
            if (CVehicle* veh = CPools::GetVehicle(static_cast<int>(trace.m_nEntityHandle)))
            {
                out = veh->GetPosition();
                return true;
            }
        }
        if (trace.m_nBlipType == BLIP_OBJECT && trace.m_nEntityHandle)
        {
            if (CObject* obj = CPools::GetObject(static_cast<int>(trace.m_nEntityHandle)))
            {
                out = obj->GetPosition();
                return true;
            }
        }

        out = trace.m_vecPos;
        if (trace.m_pEntryExit)
            trace.m_pEntryExit->GetPositionRelativeToOutsideWorld(out);
        return true;
    }

    bool TraceShowsOnRadar(const tRadarTrace& trace)
    {
        if (!trace.m_bInUse)
            return false;
        if (trace.m_nBlipDisplay != BLIP_DISPLAY_BOTH
            && trace.m_nBlipDisplay != BLIP_DISPLAY_BLIP_ONLY)
            return false;
        if (trace.m_nBlipType == BLIP_CONTACTPOINT && CTheScripts::IsPlayerOnAMission())
            return false;
        return true;
    }

    enum class RtProject
    {
        Miss,
        Inside,
        Orbit
    };

    // allowOrbitClamp: waypoint/legends/indicators may sit on orbit.
    // Orbit results must NOT be drawn into the circle-clipped Blip RT — HUD orbit pass draws them.
    RtProject ProjectWorldToBlipRt(float worldX, float worldY, const StockRadarPlane& plane,
                                   float& outX, float& outY, bool allowOrbitClamp)
    {
        if (!plane.use3D || plane.rtWidth < 1.0f || plane.rtHeight < 1.0f)
            return RtProject::Miss;

        const float cx = plane.rtWidth * 0.5f;
        const float cy = plane.rtHeight * 0.5f;
        const bool useSquare = !plane.shapeCircle;
        const float halfX = (plane.halfX > 1.0f) ? plane.halfX : cx;
        const float halfY = (plane.halfY > 1.0f) ? plane.halfY : cy;

        // For rectangular shapes (Square / Rectangle / GTA 6), halfX/halfY sit on the outer border
        // centerline (outside the RT). Use the actual visible RT interior so orbit-capable blips
        // hand off cleanly to the HUD border pass right at the visible edge with zero dead zone.
        float inHalfX = useSquare ? cx : halfX;
        float inHalfY = useSquare ? cy : halfY;
        if (allowOrbitClamp && useSquare)
        {
            const float inset = 2.0f;
            if (inHalfX > inset + 1.0f) inHalfX -= inset;
            if (inHalfY > inset + 1.0f) inHalfY -= inset;
        }

        D3DXVECTOR3 radarPos;
        RadarGeometry::WorldToRadarPos(worldX, worldY, radarPos);

        float px = 0.0f;
        float py = 0.0f;
        if (RadarGeometry::WorldToCircleScreen(
                radarPos, plane.cameraPos, plane.cameraRot,
                plane.fov, plane.nearPlane, plane.farPlane,
                plane.rtWidth, plane.rtHeight, plane.rtWidth, plane.rtHeight,
                cx, cy, px, py, plane.projectionAspect))
        {
            if (RadarGeometry::IsInsideOrbit(px, py, cx, cy, inHalfX, inHalfY, useSquare))
            {
                outX = px;
                outY = py;
                return RtProject::Inside;
            }
            if (!allowOrbitClamp)
                return RtProject::Miss;
            RadarGeometry::ClampToOrbit(px, py, cx, cy, halfX, halfY, outX, outY, useSquare);
            return RtProject::Orbit;
        }

        if (!allowOrbitClamp)
            return RtProject::Miss;

        const D3DXVECTOR3 playerPos(plane.playerRadarX, plane.playerRadarY, 0.0f);
        float angle = 0.0f;
        if (!MathUtils::DirectionToOrbitAngle(playerPos, radarPos, plane.yaw, angle))
            return RtProject::Miss;
        RadarGeometry::PointOnOrbitEdge(cx, cy, halfX, halfY, cosf(angle), sinf(angle), useSquare, outX, outY);
        return RtProject::Orbit;
    }

    float BlipRtEdgeFade(float x, float y, const StockRadarPlane& plane)
    {
        if (!RadarConfig::GetBlipEdgeFade())
            return 1.0f;
        const float fadeW = MathUtils::ScaleRadarLength(18.0f) * (plane.rtWidth / (plane.sizeX > 1.0f ? plane.sizeX : plane.rtWidth));
        return RadarGeometry::ComputeOrbitEdgeFade(
            x, y, plane.rtWidth * 0.5f, plane.rtHeight * 0.5f,
            plane.halfX, plane.halfY, !plane.shapeCircle, fadeW);
    }
}

float BlipManager::GetIconCanvasScale()
{
    // 24px base at 1080p (matching The-Definitive-UI standard)
    constexpr float kBase = 1.0f / 2.0f;
    return kBase * (static_cast<float>(RadarConfig::GetBlipIconScalePercent()) / 100.0f);
}

float BlipManager::GetStockSpriteDiameterPx(float rtScale)
{
    const float w = static_cast<float>(RsGlobal.maximumWidth);
    const float half = std::floor(w / 640.0f * 8.0f);
    return (std::max)(12.0f, half * 2.0f) * GetIconCanvasScale() * rtScale;
}

float BlipManager::GetPlayerCentreDiameterPx(float rtScale)
{
    const float w = static_cast<float>(RsGlobal.maximumWidth);
    const float stretch = w / 640.0f;
    const float base = (std::max)(24.0f, stretch * 11.0f);
    const float userScale = static_cast<float>(RadarConfig::GetBlipIconScalePercent()) / 100.0f;
    return base * userScale * rtScale;
}

float BlipManager::GetTraceMarkerDiameterPx(unsigned char blipSize, float rtScale)
{
    const float w = static_cast<float>(RsGlobal.maximumWidth);
    const float stretch = w / 640.0f;
    const float userScale = static_cast<float>(RadarConfig::GetBlipIconScalePercent()) / 100.0f;

    // Match the visual size of GTA SA's ShowRadarTraceWithHeight used for orbit indicators
    // blipSize: 1 = small, 2 = normal, 3 = large.
    // At 1080p (stretch = 3.0): blipSize 1 = 18px, blipSize 2 = 22.5px, blipSize 3 = 27px
    const float baseSize = (std::max)(12.0f, (4.5f + static_cast<float>(blipSize) * 1.5f) * stretch);
    return baseSize * userScale * rtScale;
}

void BlipManager::DrawBlipsToRenderTarget(const StockRadarPlane& plane, DxDrawPrimitives* draw,
                                          float hudRadarSizeX, float /*defaultSpriteSize*/,
                                          bool previewPedOnly)
{
    if (!draw || !plane.use3D || plane.rtWidth < 1.0f || plane.rtHeight < 1.0f)
        return;

    const float rtW = plane.rtWidth;
    const float rtH = plane.rtHeight;
    const float rtScale = rtW / (hudRadarSizeX > 1.0f ? hudRadarSizeX : rtW);
    const float spriteSize = BlipManager::GetStockSpriteDiameterPx(rtScale);
    const float playerSpriteSize = BlipManager::GetPlayerCentreDiameterPx(rtScale);

    PushDeIcons();
    draw->BeginSurface2DBatch(rtW, rtH);

    auto drawSprite = [&](int spriteId, float px, float py, float size, float angle, DWORD color) {
        if ((color >> 24) == 0)
            return;
        LPDIRECT3DTEXTURE9 tex = GetOwnedSpriteTexture(spriteId);
        if (!tex)
            return;
        const float half = size * 0.5f;
        draw->dxDrawImage2DRotatedSurface(px - half, py - half, size, size, tex, angle, color, rtW, rtH);
    };

    auto playerHeadingRad = [](CPed* ped) -> float {
        if (!ped)
            return 0.0f;
        if (!GameState::IsPedInVehicleTransition(ped))
        {
            __try { return FindPlayerHeading(0); }
            __except (EXCEPTION_EXECUTE_HANDLER) { return ped->GetHeading(); }
        }
        return ped->GetHeading();
    };

    // Negated heading + yaw give correct L/R; drop ±π (that was a 180° sprite flip).
    auto centreSpriteAngle = [&](CPed* ped, bool preview) -> float {
        if (preview)
            return -plane.yaw;
        return (-playerHeadingRad(ped)) - plane.yaw;
    };

    auto drawAtWorld = [&](float worldX, float worldY, bool allowOrbitClamp, auto&& fn) {
        float px = 0.0f;
        float py = 0.0f;
        // Orbit icons are drawn on HUD (no circle clip). RT only gets Inside.
        if (ProjectWorldToBlipRt(worldX, worldY, plane, px, py, allowOrbitClamp) != RtProject::Inside)
            return;
        // Orbit-capable blips (quest markers, checkpoints, global icons, players) transition straight
        // to the HUD margin at the edge — never edge-fade them into an invisible dead zone.
        const float fade = allowOrbitClamp ? 1.0f : BlipRtEdgeFade(px, py, plane);
        if (fade <= 0.0f)
            return;
        fn(px, py, fade);
    };

    if (previewPedOnly)
    {
        // Settings preview focuses camera on MAP_CENTER — same world as map tiles.
        const float previewWorldX = MapChunkManager::MAP_CENTER_X - RadarGeometry::RADAR_OFFSET_X;
        const float previewWorldY = MapChunkManager::MAP_CENTER_Y - RadarGeometry::RADAR_OFFSET_Y;
        float px = 0.0f, py = 0.0f;
        if (ProjectWorldToBlipRt(previewWorldX, previewWorldY, plane, px, py, false) == RtProject::Inside)
            drawSprite(RADAR_SPRITE_CENTRE, px, py, playerSpriteSize, centreSpriteAngle(nullptr, true), 0xFFFFFFFF);
        PopDeIcons();
        return;
    }

    if (!CRadar::ms_RadarTrace)
    {
        PopDeIcons();
        return;
    }

    CPed* player = FindPlayerPed();
    const float playerZ = player ? player->GetPosition().z : 0.0f;

    const int waypointIdx = FrontEndMenuManager.m_nTargetBlipIndex
        ? CRadar::GetActualBlipArrayIndex(FrontEndMenuManager.m_nTargetBlipIndex)
        : -1;

    for (unsigned int i = 0; i < MAX_RADAR_TRACES; ++i)
    {
        const tRadarTrace& trace = CRadar::ms_RadarTrace[i];
        if (!TraceShowsOnRadar(trace))
            continue;

        const unsigned char spriteId = trace.m_nRadarSprite;
        if (spriteId == RADAR_SPRITE_NORTH || spriteId == RADAR_SPRITE_CENTRE
            || spriteId == RADAR_SPRITE_LIGHT || spriteId == RADAR_SPRITE_RUNWAY)
            continue;

        CVector world{};
        if (!GetTraceWorldPos(trace, world))
            continue;

        const bool legend = IsLegendSprite(spriteId);
        const bool missionCp = (trace.m_nBlipType == BLIP_COORD || trace.m_nBlipType == BLIP_CONTACTPOINT)
            && IsMissionCheckpointSprite(spriteId);
        const bool indicator = trace.m_nBlipType == BLIP_CHAR
            || trace.m_nBlipType == BLIP_CAR
            || trace.m_nBlipType == BLIP_SPOTLIGHT
            || missionCp;
        const bool waypoint = (static_cast<int>(i) == waypointIdx) || (spriteId == RADAR_SPRITE_WAYPOINT);
        // Legends + waypoint: always HUD above border (Inside and Orbit). Never Blip RT.
        if (legend || waypoint)
            continue;
        const bool globalSprite = (trace.m_nBlipType == BLIP_COORD || trace.m_nBlipType == BLIP_CONTACTPOINT)
            && !trace.m_bShortRange
            && spriteId != RADAR_SPRITE_NONE;
        // Indicators & global SA-MP map icons: Inside → RT under border; Orbit → HUD margin.
        const bool allowOrbit = indicator || globalSprite;

        drawAtWorld(world.x, world.y, allowOrbit, [&](float px, float py, float fade) {
            if (spriteId != RADAR_SPRITE_NONE)
            {
                const BYTE alpha = (BYTE)((255.0f * fade) + 0.5f);
                const DWORD color = D3DCOLOR_ARGB(alpha, 255, 255, 255);
                drawSprite(spriteId, px, py, spriteSize, 0.0f, color);
                return;
            }

            const DWORD baseColor = TraceColorToD3D(trace.m_nColour, trace.m_bBright != 0, trace.m_bFriendly != 0);
            const BYTE alpha = (BYTE)((float)((baseColor >> 24) & 0xFF) * fade);
            const DWORD color = (baseColor & 0x00FFFFFF) | (alpha << 24);

            const float traceSize = BlipManager::GetTraceMarkerDiameterPx(static_cast<unsigned char>(trace.m_nBlipSize), rtScale);

            const eHeightIndicatorType heightType = GetHeightIndicatorType(world.z, playerZ);
            draw->dxDrawGTAIndicatorBlipSurface(px, py, traceSize, color, heightType, rtW, rtH);
        });
    }

    // Flush all indicator borders & fills in 1 draw call BEFORE player arrow (stays on top)
    draw->FlushSurfaceIndicators();

    // Draw player indicator last at full 100% opacity (never edge-faded or hidden under other blips).
    if (player)
    {
        const CVector pos = player->GetPosition();
        const float angle = centreSpriteAngle(player, false);
        float px = 0.0f, py = 0.0f;
        if (ProjectWorldToBlipRt(pos.x, pos.y, plane, px, py, false) == RtProject::Inside)
            drawSprite(RADAR_SPRITE_CENTRE, px, py, playerSpriteSize, angle, 0xFFFFFFFF);
    }

    draw->EndSurface2DBatch();
    PopDeIcons();
}

void BlipManager::PushDeIcons()
{
    if (++s_deSwapDepth != 1)
        return;
    s_deSwapped = false;
    if (!RadarConfig::GetDeIcons() || !CRadar::RadarBlipSprites)
        return;
    RwTexDictionary* txd = EnsureDeTxd();
    if (!txd)
        return;

    static RwTexDictionary* s_cachedDeTxd = nullptr;
    static RwTexture*       s_deTextures[MAX_BLIP_ID + 1] = {};
    if (s_cachedDeTxd != txd)
    {
        s_cachedDeTxd = txd;
        ZeroMemory(s_deTextures, sizeof(s_deTextures));
        for (int i = 0; i <= MAX_BLIP_ID; ++i)
        {
            if (i == RADAR_SPRITE_LIGHT || i == RADAR_SPRITE_RUNWAY)
                continue;
            char texName[16];
            sprintf_s(texName, "%d", i);
            s_deTextures[i] = RwTexDictionaryFindNamedTexture(txd, texName);
        }
    }

    ZeroMemory(s_replacedSprites, sizeof(s_replacedSprites));
    for (int i = 0; i <= MAX_BLIP_ID; ++i)
    {
        RwTexture* deTex = s_deTextures[i];
        if (!deTex)
            continue;
        s_savedSprites[i] = CRadar::RadarBlipSprites[i].m_pTexture;
        s_replacedSprites[i] = true;
        CRadar::RadarBlipSprites[i].m_pTexture = deTex;
        s_deSwapped = true;
    }
}

void BlipManager::PopDeIcons()
{
    if (s_deSwapDepth <= 0)
        return;
    if (--s_deSwapDepth != 0)
        return;
    if (!s_deSwapped || !CRadar::RadarBlipSprites)
    {
        s_deSwapped = false;
        return;
    }
    for (int i = 0; i <= MAX_BLIP_ID; ++i)
    {
        if (!s_replacedSprites[i])
            continue;
        CRadar::RadarBlipSprites[i].m_pTexture = s_savedSprites[i];
        s_replacedSprites[i] = false;
        s_savedSprites[i] = nullptr;
    }
    s_deSwapped = false;
}

bool BlipManager::IsLegendSprite(unsigned char spriteId)
{
    switch (spriteId)
    {
    case RADAR_SPRITE_BIGSMOKE:
    case RADAR_SPRITE_CATALINAPINK:
    case RADAR_SPRITE_CESARVIAPANDO:
    case RADAR_SPRITE_CJ:
    case RADAR_SPRITE_CRASH1:
    case RADAR_SPRITE_MCSTRAP:
    case RADAR_SPRITE_OGLOC:
    case RADAR_SPRITE_RYDER:
    case RADAR_SPRITE_SWEET:
    case RADAR_SPRITE_THETRUTH:
    case RADAR_SPRITE_TORENORANCH:
    case RADAR_SPRITE_WOOZIE:
    case RADAR_SPRITE_ZERO:
        return true;
    default:
        return false;
    }
}

bool BlipManager::IsMissionCheckpointSprite(unsigned char spriteId)
{
    switch (spriteId)
    {
    case RADAR_SPRITE_NONE:
    case RADAR_SPRITE_QMARK:
        return true;
    default:
        return false;
    }
}

eHeightIndicatorType BlipManager::GetHeightIndicatorType(float blipZ, float playerZ, float threshold)
{
    const float diff = blipZ - playerZ;
    if (diff > threshold)
        return HEIGHT_INDICATOR_ABOVE;
    if (diff < -threshold)
        return HEIGHT_INDICATOR_BELOW;
    return HEIGHT_INDICATOR_SAME;
}

DWORD BlipManager::TraceColorToD3D(unsigned int blipColour, bool bright, bool friendly)
{
    if (blipColour == 1005)
        return D3DCOLOR_ARGB(255, 235, 30, 30); // SA-MP checkpoint: Pure Red!

    if (blipColour == 1006)
        return D3DCOLOR_ARGB(255, 255, 215, 0); // SA-MP race finish: Gold/Yellow!

    CRGBA color = CRadar::GetRadarTraceColour(blipColour, bright ? 1 : 0, friendly ? 1 : 0);
    return D3DCOLOR_ARGB(color.a, color.r, color.g, color.b);
}
