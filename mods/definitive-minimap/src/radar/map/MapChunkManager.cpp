/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/radar/map/MapChunkManager.cpp
 *  PURPOSE:     144 radar map tiles - load, cache and cull by camera radius
 *
 *****************************************************************************/

#include "MapChunkManager.h"
#include "../../../../../shared/MapStatus.h"
#include "plugin.h"
#include "Radar.h"
#include "Config.h"
#include "ModPaths.h"
#include "TxdManager.h"
#include "CFileLoader.h"
#include "RenderWare.h"
#include <d3dx9.h>
#include <cstring>
#include <cmath>
#include <string>

const float MapChunkManager::MAP_WIDTH     = 6000.0f;
const float MapChunkManager::MAP_HEIGHT    = 6000.0f;
const float MapChunkManager::MAP_CENTER_X  = 3000.0f;
const float MapChunkManager::MAP_CENTER_Y  = -3000.0f;

static LPDIRECT3DTEXTURE9 CopyRwTextureFromD3D(LPDIRECT3DDEVICE9 pDevice, RwTexture* rwTex)
{
    if (!pDevice || !rwTex)
        return nullptr;

    RwRaster* raster = RwTextureGetRaster(rwTex);
    if (!raster)
        return nullptr;

    constexpr uintptr_t kRwD3D9RasterExtOffset = 0xB4E9E0;
    const int extOff = *reinterpret_cast<int*>(kRwD3D9RasterExtOffset);
    if (extOff <= 0)
        return nullptr;

    struct RasterExt
    {
        IDirect3DTexture9* texture;
    };
    auto* ext = reinterpret_cast<RasterExt*>(reinterpret_cast<unsigned char*>(raster) + extOff);
    IDirect3DTexture9* src = ext ? ext->texture : nullptr;
    if (!src)
        return nullptr;

    D3DSURFACE_DESC desc{};
    if (FAILED(src->GetLevelDesc(0, &desc)) || desc.Width == 0 || desc.Height == 0)
        return nullptr;

    // Fast path for DXT1/DXT3/DXT5 compressed textures (e.g. GTA 6 radar TXDs):
    // Copy compressed blocks directly into a D3DPOOL_MANAGED texture (~18 MB vs 144 MB, instant switch).
    const bool isDxt = (desc.Format == D3DFMT_DXT1 || desc.Format == D3DFMT_DXT3 || desc.Format == D3DFMT_DXT5);
    if (isDxt && desc.Pool == D3DPOOL_MANAGED)
    {
        LPDIRECT3DTEXTURE9 dst = nullptr;
        if (SUCCEEDED(pDevice->CreateTexture(desc.Width, desc.Height, 1, 0, desc.Format, D3DPOOL_MANAGED, &dst, nullptr)) && dst)
        {
            D3DLOCKED_RECT srcLock{}, dstLock{};
            if (SUCCEEDED(src->LockRect(0, &srcLock, nullptr, D3DLOCK_READONLY)))
            {
                if (SUCCEEDED(dst->LockRect(0, &dstLock, nullptr, 0)))
                {
                    const UINT blockRows = (desc.Height + 3) / 4;
                    const UINT blockCols = (desc.Width + 3) / 4;
                    const UINT blockBytes = (desc.Format == D3DFMT_DXT1) ? 8u : 16u;
                    const UINT rowBytes = blockCols * blockBytes;
                    for (UINT r = 0; r < blockRows; ++r)
                    {
                        memcpy(
                            static_cast<unsigned char*>(dstLock.pBits) + r * dstLock.Pitch,
                            static_cast<const unsigned char*>(srcLock.pBits) + r * srcLock.Pitch,
                            rowBytes);
                    }
                    dst->UnlockRect(0);
                    src->UnlockRect(0);
                    return dst;
                }
                src->UnlockRect(0);
            }
            dst->Release();
        }
    }

    // General D3DX surface copy (handles any compressed/uncompressed format)
    LPDIRECT3DTEXTURE9 dst = nullptr;
    if (FAILED(D3DXCreateTexture(pDevice, desc.Width, desc.Height, 1, 0,
                                 D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &dst)) || !dst)
        return nullptr;

    IDirect3DSurface9* srcSurf = nullptr;
    IDirect3DSurface9* dstSurf = nullptr;
    if (FAILED(src->GetSurfaceLevel(0, &srcSurf)) || FAILED(dst->GetSurfaceLevel(0, &dstSurf)))
    {
        if (srcSurf) srcSurf->Release();
        if (dstSurf) dstSurf->Release();
        dst->Release();
        return nullptr;
    }

    const HRESULT hr = D3DXLoadSurfaceFromSurface(
        dstSurf, nullptr, nullptr, srcSurf, nullptr, nullptr, D3DX_FILTER_NONE, 0);
    srcSurf->Release();
    dstSurf->Release();
    if (FAILED(hr))
    {
        dst->Release();
        return nullptr;
    }
    return dst;
}

static LPDIRECT3DTEXTURE9 RwTextureToD3D9(LPDIRECT3DDEVICE9 pDevice, RwTexture* rwTex)
{
    if (!pDevice || !rwTex)
        return nullptr;

    // Prefer direct D3D9 copy first (supports DXT1/DXT3/DXT5 compressed TXDs where RwImageSetFromRaster fails)
    if (LPDIRECT3DTEXTURE9 direct = CopyRwTextureFromD3D(pDevice, rwTex))
        return direct;

    RwRaster* raster = RwTextureGetRaster(rwTex);
    if (!raster)
        return nullptr;

    int w = RwRasterGetWidth(raster);
    int h = RwRasterGetHeight(raster);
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
    HRESULT hr = pDevice->CreateTexture((UINT)w, (UINT)h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &d3dTex, nullptr);
    if (FAILED(hr) || !d3dTex)
    {
        RwImageFreePixels(img);
        RwImageDestroy(img);
        return nullptr;
    }

    D3DLOCKED_RECT locked;
    if (SUCCEEDED(d3dTex->LockRect(0, &locked, nullptr, 0)))
    {
        RwUInt8* src = RwImageGetPixels(img);
        int srcStride = RwImageGetStride(img);
        int dstStride = locked.Pitch;
        for (int y = 0; y < h; y++)
        {
            RwUInt8* rowSrc = src + y * srcStride;
            RwUInt8* rowDst = (RwUInt8*)locked.pBits + y * dstStride;
            for (int x = 0; x < w; x++)
            {
                int off = x * 4;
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

MapChunkManager::MapChunkManager(LPDIRECT3DDEVICE9 pDevice)
    : m_pDevice(pDevice)
    , m_pMapTxd(nullptr)
    , m_initialized(false)
    , m_stockReady(false)
    , m_previewTileFallback(false)
    , m_loadedStyle(-1)
{
    ZeroMemory(m_chunks, sizeof(m_chunks));
    ZeroMemory(m_stockChunks, sizeof(m_stockChunks));
    ZeroMemory(m_loaded, sizeof(m_loaded));
}

MapChunkManager::~MapChunkManager()
{
    Cleanup();
}

void MapChunkManager::ReleaseCustomChunks()
{
    for (int i = 0; i < MAP_CHUNKS_COUNT; ++i)
    {
        if (m_chunks[i])
        {
            m_chunks[i]->Release();
            m_chunks[i] = nullptr;
        }
        m_loaded[i] = false;
    }

    if (m_pMapTxd)
    {
        RwTexDictionaryDestroy(m_pMapTxd);
        m_pMapTxd = nullptr;
    }
}

bool MapChunkManager::LoadTxdForStyle(int effectiveStyle)
{
    ReleaseCustomChunks();

    const auto style = static_cast<RadarConfig::MapStyle>(effectiveStyle);
    if (style == RadarConfig::MapStyle::Classic)
    {
        EnsureStockChunks();
        m_loadedStyle = effectiveStyle;
        m_initialized = m_stockReady;
        MapStatus::Asset(style == RadarConfig::MapStyle::Classic ?
            (m_stockReady ? "stock" : "stock-failed") :
            (m_stockReady ? "txd-fallback-stock" : "txd-and-stock-failed"), effectiveStyle,-1);
        return m_stockReady;
    }

    if (style == RadarConfig::MapStyle::Winter && m_pDevice)
    {
        const std::string winterCandidates[] = {
            ModPaths::GetModDataDirectory() + "mapwinter.png",
            ModPaths::GetPluginDirectory() + "mapwinter.png",
            ModPaths::GetGameDirectory() + "DefinitiveMinimap\\mapwinter.png",
            ModPaths::GetGameDirectory() + "modloader\\ASI mods (by moduri.ro)\\DefinitiveMinimap\\mapwinter.png",
            ModPaths::GetGameDirectory() + "modloader\\ASI mods (by moduri.ro)\\MapaPeM\\mapwinter.png",
            ModPaths::GetGameDirectory() + "MapaPeM\\mapwinter.png"
        };
        std::string foundPng;
        for (const auto& cand : winterCandidates)
        {
            if (!cand.empty() && GetFileAttributesA(cand.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                foundPng = cand;
                break;
            }
        }
        if (!foundPng.empty())
        {
            constexpr UINT kGrid = 12;
            constexpr UINT kTileSz = 256;
            constexpr UINT kFullSz = kGrid * kTileSz; // 3072x3072 (4x sharper in 3D view)
            LPDIRECT3DTEXTURE9 fullTex = nullptr;
            if (SUCCEEDED(D3DXCreateTextureFromFileExA(
                    m_pDevice, foundPng.c_str(), kFullSz, kFullSz, 1, 0,
                    D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, D3DX_FILTER_LINEAR,
                    D3DX_FILTER_NONE, 0, nullptr, nullptr, &fullTex)) && fullTex)
            {
                D3DLOCKED_RECT srcLock{};
                if (SUCCEEDED(fullTex->LockRect(0, &srcLock, nullptr, D3DLOCK_READONLY)))
                {
                    int okCount = 0;
                    for (UINT row = 0; row < kGrid; ++row)
                    {
                        for (UINT col = 0; col < kGrid; ++col)
                        {
                            const UINT idx = row * kGrid + col;
                            LPDIRECT3DTEXTURE9 tile = nullptr;
                            // Full mipmap chain (MipLevels = 0) so 3D oblique perspective stays sharp with anisotropic filtering
                            if (SUCCEEDED(m_pDevice->CreateTexture(kTileSz, kTileSz, 0, 0,
                                    D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tile, nullptr)) && tile)
                            {
                                D3DLOCKED_RECT dstLock{};
                                if (SUCCEEDED(tile->LockRect(0, &dstLock, nullptr, 0)))
                                {
                                    for (UINT y = 0; y < kTileSz; ++y)
                                    {
                                        const unsigned char* srcRow =
                                            static_cast<const unsigned char*>(srcLock.pBits)
                                            + (row * kTileSz + y) * srcLock.Pitch
                                            + (col * kTileSz) * 4;
                                        unsigned char* dstRow =
                                            static_cast<unsigned char*>(dstLock.pBits)
                                            + y * dstLock.Pitch;
                                        memcpy(dstRow, srcRow, kTileSz * 4);
                                    }
                                    tile->UnlockRect(0);
                                    D3DXFilterTexture(tile, nullptr, 0, D3DX_FILTER_BOX);
                                    m_chunks[idx] = tile;
                                    m_loaded[idx] = true;
                                    ++okCount;
                                }
                                else
                                {
                                    tile->Release();
                                }
                            }
                        }
                    }
                    fullTex->UnlockRect(0);
                    fullTex->Release();
                    if (okCount > 0)
                    {
                        m_loadedStyle = effectiveStyle;
                        m_initialized = true;
                        MapStatus::Asset("winter",effectiveStyle,okCount);
                        return true;
                    }
                }
                else
                {
                    fullTex->Release();
                }
            }
        }
    }

    const char* primaryFile = "map.txd";
    if (style == RadarConfig::MapStyle::GTA6Day)
        primaryFile = "gta6_day.txd";
    else if (style == RadarConfig::MapStyle::GTA6Night)
        primaryFile = "gta6_night.txd";
    else if (style == RadarConfig::MapStyle::Improved)
        primaryFile = "improved_map.txd";

    auto tryLoadFile = [&](const char* fileName) -> bool {
        const std::string candidates[] = {
            ModPaths::GetModDataDirectory() + fileName,
            ModPaths::GetGameDirectory() + std::string("DefinitiveMinimap\\") + fileName,
            ModPaths::GetPluginDirectory() + fileName,
            ModPaths::GetPluginDirectory() + std::string("DefinitiveMinimap\\") + fileName,
            ModPaths::GetGameDirectory() + std::string("The-Definitive-UI.SA\\") + fileName,
            ModPaths::GetPluginDirectory() + std::string("The-Definitive-UI.SA\\") + fileName
        };

        for (const auto& cand : candidates)
        {
            if (cand.empty())
                continue;
            if (GetFileAttributesA(cand.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                m_pMapTxd = CFileLoader::LoadTexDictionary(cand.c_str());
                if (m_pMapTxd)
                    return true;
            }
        }
        return false;
    };

    bool loadedTxd = tryLoadFile(primaryFile);
    if (!loadedTxd && style != RadarConfig::MapStyle::Definitive)
        loadedTxd = tryLoadFile("map.txd");

    if (!loadedTxd && style == RadarConfig::MapStyle::Definitive)
    {
        const std::string legacyCandidates[] = {
            PLUGIN_PATH(Radar::Path::MapTxd),
            PLUGIN_PATH(Radar::Path::FallbackMapTxd)
        };
        for (const auto& cand : legacyCandidates)
        {
            if (!cand.empty() && GetFileAttributesA(cand.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                m_pMapTxd = CFileLoader::LoadTexDictionary(cand.c_str());
                if (m_pMapTxd)
                {
                    loadedTxd = true;
                    break;
                }
            }
        }
    }

    m_loadedStyle = effectiveStyle;

    if (!loadedTxd || !m_pMapTxd)
    {
        EnsureStockChunks();
        m_initialized = m_stockReady;
        MapStatus::Asset(style == RadarConfig::MapStyle::Classic ?
            (m_stockReady ? "stock" : "stock-failed") :
            (m_stockReady ? "txd-fallback-stock" : "txd-and-stock-failed"), effectiveStyle,-1);
        return m_stockReady;
    }

    m_initialized = true;
    LoadAllChunks();
    int count=0;
    for (int i=0;i<144;++i) if(m_loaded[i]) ++count;
    MapStatus::Asset(count==144 ? "txd" : "txd-incomplete",effectiveStyle,count);

    // All 144 tiles are copied into D3DPOOL_MANAGED textures; destroy the RW TXD to save RAM.
    if (m_pMapTxd)
    {
        RwTexDictionaryDestroy(m_pMapTxd);
        m_pMapTxd = nullptr;
    }
    return true;
}

bool MapChunkManager::Initialize()
{
    if (m_initialized && m_loadedStyle == static_cast<int>(RadarConfig::GetEffectiveMapStyle()))
        return true;

    return LoadTxdForStyle(static_cast<int>(RadarConfig::GetEffectiveMapStyle()));
}

void MapChunkManager::SyncMapStyle()
{
    const int desired = static_cast<int>(RadarConfig::GetEffectiveMapStyle());
    static DWORD s_lastRetryTick = 0;
    if (m_loadedStyle == desired)
    {
        if (m_initialized || m_stockReady)
            return;
        const DWORD now = GetTickCount();
        if (now - s_lastRetryTick < 2000)
            return;
        s_lastRetryTick = now;
    }
    else
    {
        s_lastRetryTick = GetTickCount();
    }

    LoadTxdForStyle(desired);
}

void MapChunkManager::EnsureStockChunks()
{
    if (m_stockReady || !m_pDevice)
        return;

    static DWORD s_lastStockAttemptTick = 0;
    const DWORD now = GetTickCount();
    if (s_lastStockAttemptTick != 0 && now - s_lastStockAttemptTick < 2000)
        return;
    s_lastStockAttemptTick = now;

    int pluginTiles = 0;
    for (int i = 0; i < MAP_CHUNKS_COUNT; ++i)
    {
        if (m_chunks[i])
            ++pluginTiles;
    }
    if (pluginTiles > 0 && m_previewTileFallback)
        return;

    const int loaded = TxdManager::LoadStockRadarTiles(m_pDevice, m_stockChunks, MAP_CHUNKS_COUNT);
    if (loaded > 0)
        m_stockReady = true;
}

void MapChunkManager::LoadAllChunks()
{
    if (!m_pMapTxd)
        return;

    for (int index = 0; index < MAP_CHUNKS_COUNT; ++index)
    {
        if (m_chunks[index])
            continue;

        char texName[32];
        sprintf_s(texName, "radar%02d", index);

        RwTexture* rwTex = RwTexDictionaryFindNamedTexture(m_pMapTxd, texName);
        if (!rwTex)
            continue;

        m_chunks[index] = RwTextureToD3D9(m_pDevice, rwTex);
        m_loaded[index] = (m_chunks[index] != nullptr);
    }
}

float MapChunkManager::ComputeVisibleRadius(float cameraZ, float fov, float offsetY, float pitch, bool isInAircraft)
{
    // Soft pre-filter around player focus; FOV/NDC cull does the real work.
    // Camera is |offsetY| behind the icon and pitched down — the look ray hits
    // ground far ahead of the player; radius must cover that trapezoid.
    const float absOffset = fabsf(offsetY);
    float visibleRadius = cameraZ * tanf(fov * 0.5f) * 2.0f;

    const float absPitch = fabsf(pitch);
    if (absPitch > 0.05f && absPitch < 1.45f)
    {
        // Distance along view from camera to z=0; conservative radius from focus.
        const float lookGroundDist = cameraZ / tanf(absPitch);
        if (lookGroundDist > visibleRadius)
            visibleRadius = lookGroundDist;
    }

    visibleRadius += absOffset * 1.75f;
    if (isInAircraft)
        visibleRadius *= 1.35f;
    visibleRadius *= 1.15f;
    visibleRadius *= RadarConfig::GetCullRadiusMul();
    visibleRadius += RadarConfig::GetCullRadiusAdd();
    return visibleRadius;
}

void MapChunkManager::Cleanup()
{
    ReleaseCustomChunks();

    for (int i = 0; i < MAP_CHUNKS_COUNT; ++i)
    {
        if (m_stockChunks[i])
        {
            m_stockChunks[i]->Release();
            m_stockChunks[i] = nullptr;
        }
    }
    m_stockReady = false;
    m_initialized = false;
    m_loadedStyle = -1;
}

LPDIRECT3DTEXTURE9 MapChunkManager::GetChunk(int index) const
{
    if (index < 0 || index >= MAP_CHUNKS_COUNT)
        return nullptr;

    const bool wantCustom = RadarConfig::GetCustomRadarTxd();
    LPDIRECT3DTEXTURE9 primary = wantCustom ? m_chunks[index] : m_stockChunks[index];
    if (primary)
        return primary;

    // Automatic fallback: if preferred source does not have tile, fallback to alternate source
    LPDIRECT3DTEXTURE9 fallback = wantCustom ? m_stockChunks[index] : m_chunks[index];
    return fallback;
}

bool MapChunkManager::IsChunkLoaded(int index) const
{
    return GetChunk(index) != nullptr;
}

int MapChunkManager::GetLoadedChunksCount() const
{
    int count = 0;
    for (int i = 0; i < MAP_CHUNKS_COUNT; ++i)
        if (m_loaded[i])
            ++count;
    return count;
}

int MapChunkManager::GetReadyTileCount() const
{
    int count = 0;
    for (int i = 0; i < MAP_CHUNKS_COUNT; ++i)
    {
        if (GetChunk(i))
            ++count;
    }
    return count;
}
