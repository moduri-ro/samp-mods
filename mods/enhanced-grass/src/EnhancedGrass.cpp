#include "EnhancedGrass.h"
#include "Config.h"
#include "GrassShaders.h"

#include "plugin.h"
#include "RenderWare.h"
#include "game_sa/CWorld.h"
#include "game_sa/CCamera.h"
#include "game_sa/CTimer.h"
#include "game_sa/CWeather.h"
#include "game_sa/CTimeCycle.h"
#include "game_sa/CPlantMgr.h"
#include "game_sa/CPools.h"
#include "game_sa/CBuilding.h"
#include "game_sa/CModelInfo.h"
#include "game_sa/CColModel.h"
#include "game_sa/CColTriangle.h"
#include "CompressedVector.h"
#include "game_sa/CGame.h"
#include "game_sa/CPed.h"
#include "game_sa/CVehicle.h"

#include <d3d9.h>
#include <d3dx9.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <vector>
#include <deque>
#include <algorithm>
#include <string>

namespace
{
    // =========================================================================
    // Runtime Logging
    // =========================================================================
    void LogInfo(const char* fmt, ...)
    {
        static bool s_firstLog = true;
        const std::string path = Config::GetLogPath();
        FILE* f = fopen(path.c_str(), s_firstLog ? "w" : "a");
        if (!f) return;
        s_firstLog = false;

        SYSTEMTIME st;
        GetLocalTime(&st);
        fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

        va_list args;
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fprintf(f, "\n");
        fflush(f);
        fclose(f);
    }

    static PVOID s_vehHandle = nullptr;

    LONG WINAPI GrassVehHandler(EXCEPTION_POINTERS* ep)
    {
        DWORD code = ep->ExceptionRecord->ExceptionCode;
        if (code == 0xE06D7363 || code == 0x406D1388 || code == 0x40010006 || code == 0x4001000A)
            return EXCEPTION_CONTINUE_SEARCH;

        PVOID addr = ep->ExceptionRecord->ExceptionAddress;
        LogInfo("!!! CRASH EXCEPTION: code 0x%08X at address 0x%p !!!", code, addr);

        HMODULE hMod = NULL;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(addr), &hMod) && hMod)
        {
            char modName[MAX_PATH] = { 0 };
            GetModuleFileNameA(hMod, modName, MAX_PATH);
            LogInfo("  Faulting module: %s (base 0x%p, offset 0x%X)", modName, hMod, static_cast<DWORD>(reinterpret_cast<uintptr_t>(addr) - reinterpret_cast<uintptr_t>(hMod)));
        }

        if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
        {
            ULONG_PTR rw = ep->ExceptionRecord->ExceptionInformation[0];
            ULONG_PTR badAddr = ep->ExceptionRecord->ExceptionInformation[1];
            LogInfo("  Access violation: %s address 0x%p", (rw == 0) ? "reading" : ((rw == 1) ? "writing" : "executing"), reinterpret_cast<void*>(badAddr));
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // =========================================================================
    // GTA SA Engine Structures
    // =========================================================================

    // Exact GTA SA PPTriPlant structure (0x5C = 92 bytes) passed to CGrassRenderer::DrawTriPlants
    struct PPTriPlant
    {
        CVector V1;             // +0x00
        CVector V2;             // +0x0C
        CVector V3;             // +0x18
        CVector center;         // +0x24
        uint16_t model_id;      // +0x30
        uint16_t num_plants;    // +0x32
        CVector2D scale;        // +0x34 (x = scaleXY, y = scaleZ)
        RwTexture* texture;     // +0x3C
        RwRGBA color;           // +0x40
        uint8_t intensity;      // +0x44
        uint8_t intensity_var;  // +0x45
        uint16_t pad46;         // +0x46
        float seed;             // +0x48
        float scale_var_xy;     // +0x4C
        float scale_var_z;      // +0x50
        float wind_bend_scale;  // +0x54
        float wind_bend_var;    // +0x58
    };
    static_assert(sizeof(PPTriPlant) == 0x5C, "PPTriPlant must be 0x5C bytes");

    // Stream 0: 20 bytes per vertex (POSITION + TEXCOORD0)
    struct GrassVertex
    {
        float x, y, z;
        float u, v;
    };

    // Stream 1: 56 bytes (0x38) per instance
    struct GrassInstance
    {
        float posX, posY, posZ, widthScale;               // TEXCOORD1 (float4)
        float heightScale, slopeTiltX, slopeTiltY, phase; // TEXCOORD2 (float4)
        D3DCOLOR seedColor;                               // COLOR0    (D3DCOLOR)
        D3DCOLOR tintAndAlpha;                            // COLOR1    (D3DCOLOR)
        float dayPre, normalizedIndex, nightPre, pad0;    // TEXCOORD3 (float4)
    };

    struct GrassMeshSlot
    {
        IDirect3DVertexBuffer9* vb = nullptr;
        IDirect3DIndexBuffer9* ib = nullptr;
        UINT numVertices = 0;
        UINT numPrimitives = 0;
        float opacityMul = 1.0f;
        bool valid = false;

        void Release()
        {
            if (vb) { vb->Release(); vb = nullptr; }
            if (ib) { ib->Release(); ib = nullptr; }
            numVertices = 0;
            numPrimitives = 0;
            valid = false;
        }
    };

    struct CachedTriBatch
    {
        CVector center;
        float radius = 0.0f;
        uint32_t offset = 0;
        uint32_t count = 0;
        int slotIdx = 0;
    };

    struct GeomConfigSnapshot
    {
        float density = 0.0f;
        float width = 0.0f;
        float widthVar = 0.0f;
        float height = 0.0f;
        bool slope = false;
        float slopeTilt = 0.0f;
        float maxSlope = 0.0f;

        static GeomConfigSnapshot Capture()
        {
            return {
                Config::GetDensity(),
                Config::GetWidth(),
                Config::GetWidthVariation(),
                Config::GetHeight(),
                Config::GetSlope(),
                Config::GetSlopeTilt(),
                Config::GetMaxSlope()
            };
        }

        bool operator!=(const GeomConfigSnapshot& o) const
        {
            return density != o.density || width != o.width || widthVar != o.widthVar ||
                   height != o.height || slope != o.slope || slopeTilt != o.slopeTilt ||
                   maxSlope != o.maxSlope;
        }
    };

    struct BuildingGrassCache
    {
        uint32_t lastSeenFrame = 0;
        uint32_t poolSlot = 0;
        CBuilding* entityPtr = nullptr;
        int modelIndex = -1;
        CColModel* colModel = nullptr;
        GeomConfigSnapshot cfgSnap;
        bool hasColLoaded = false;
        bool complete = false;
        bool active = false;
        int nextTriIdx = 0;
        int totalTris = 0;
        CVector center;
        float radius = 0.0f;
        std::vector<CachedTriBatch> batches;
        std::vector<GrassInstance> instances;

        void Reset(uint32_t slot, CBuilding* ent, CColModel* col, const GeomConfigSnapshot& snap)
        {
            lastSeenFrame = 0;
            poolSlot = slot;
            entityPtr = ent;
            modelIndex = ent ? ent->m_nModelIndex : -1;
            colModel = col;
            cfgSnap = snap;
            hasColLoaded = false;
            complete = false;
            active = true;
            nextTriIdx = 0;
            totalTris = 0;
            radius = 0.0f;
            batches.clear();
            instances.clear();
        }
    };

    struct GrassSlice
    {
        int32_t cacheIdx = -1;
        uint32_t offset = 0;
        uint32_t count = 0;
    };

    struct TrampleTrailNode
    {
        CVector pos = { 0.0f, 0.0f, 0.0f };
        float baseRadius = 0.0f;
        float spawnTimeSec = -1000.0f;
        bool active = false;
    };

    // =========================================================================
    // Module State
    // =========================================================================
    bool s_initialized = false;
    bool s_sampGrassNopped = false;
    uint8_t s_origPlantUpdateBytes[5] = { 0xE8, 0x42, 0x0E, 0x0A, 0x00 };
    bool s_isCustomGrassActive = false;
    bool s_builtNaturalState = false;

    uint32_t s_origPlantMgrRenderCall = 0; // Original target of near call at 0x0053E103
    uint32_t s_origDrawTriPlantsCall = 0;  // Original target of near call at 0x005DB10F

    RwTexDictionary* s_pCustomGrassTxd = nullptr;
    bool s_txdLoadAttempted = false;

    IDirect3DVertexDeclaration9* s_pVertexDecl = nullptr;
    IDirect3DVertexShader9* s_pVS = nullptr;
    IDirect3DPixelShader9* s_pPS = nullptr;
    IDirect3DVertexBuffer9* s_pInstanceVB = nullptr;
    UINT s_instanceVBCapacity = 0;
    UINT s_instanceVBCursor = 0;
    DWORD s_maxAnisotropy = 0;

    IDirect3DVertexShader9* s_pFarVS = nullptr;
    IDirect3DPixelShader9* s_pFarPS = nullptr;
    IDirect3DStateBlock9* s_pSavedStateBlock = nullptr;

    // 16 slots (4 plant sets x 4 texture/model slots per set)
    GrassMeshSlot s_highLodMeshes[16];
    GrassMeshSlot s_lowLodMeshes[16];
    GrassMeshSlot s_ultraFarMeshes[16];
    RwTexture* s_slotLastVanillaTex[16] = { nullptr };

    // Zero-copy per-frame instance slice references per slot (0..15)
    std::vector<GrassSlice> s_nearSlices[16];
    std::vector<GrassSlice> s_midFarSlices[16];
    std::vector<GrassSlice> s_ultraFarSlices[16];
    uint32_t s_nearSliceTotal[16] = { 0 };
    uint32_t s_midFarSliceTotal[16] = { 0 };
    uint32_t s_ultraFarSliceTotal[16] = { 0 };

    struct FrustumPlane
    {
        float a, b, c, d;
    };

    struct FrustumPlanes
    {
        FrustumPlane planes[5]; // Left, Right, Bottom, Top, Near
        bool valid = false;

        void ExtractFromRowMajorVP(const D3DXMATRIX& m)
        {
            auto normPlane = [](float a, float b, float c, float d) -> FrustumPlane
            {
                const float len = sqrtf(a * a + b * b + c * c);
                if (len > 1e-6f)
                {
                    const float inv = 1.0f / len;
                    return { a * inv, b * inv, c * inv, d * inv };
                }
                return { 0.0f, 0.0f, 0.0f, 1.0f };
            };

            planes[0] = normPlane(m._14 + m._11, m._24 + m._21, m._34 + m._31, m._44 + m._41);
            planes[1] = normPlane(m._14 - m._11, m._24 - m._21, m._34 - m._31, m._44 - m._41);
            planes[2] = normPlane(m._14 + m._12, m._24 + m._22, m._34 + m._32, m._44 + m._42);
            planes[3] = normPlane(m._14 - m._12, m._24 - m._22, m._34 - m._32, m._44 - m._42);
            planes[4] = normPlane(m._13,         m._23,         m._33,         m._43);
            valid = true;
        }

        bool IntersectsSphere(const CVector& center, float radius) const
        {
            if (!valid)
                return true;
            for (int p = 0; p < 5; ++p)
            {
                const float dist = planes[p].a * center.x + planes[p].b * center.y + planes[p].c * center.z + planes[p].d;
                if (dist < -radius)
                    return false;
            }
            return true;
        }
    };

    // Persistent trample trail ring buffer
    TrampleTrailNode s_trampleTrail[8];
    int s_trampleWriteIdx = 1;
    CVector s_lastTrampleRecordPos = { 0.0f, 0.0f, -10000.0f };

    // Flat O(1) slot-indexed per-building instance cache (std::deque guarantees pointer/reference stability)
    std::deque<BuildingGrassCache> s_grassCaches;
    std::vector<int32_t> s_slotToCache;
    std::vector<int32_t> s_freeCacheSlots;
    size_t s_activeCacheCount = 0;
    size_t s_pruneCursor = 0;
    double s_lastCollectMs = 0.0;
    int s_lastBuiltTris = 0;

    // Fast O(1) LUTs to reject non-grass buildings/surfaces without scanning triangles or allocating cache entries
    constexpr int kMaxCachedModelId = 26000;
    int8_t s_modelHasGrass[kMaxCachedModelId] = { 0 }; // 0=unknown, 1=hasGrass, -1=noGrass
    CColModel* s_modelColPtr[kMaxCachedModelId] = { nullptr };
    bool s_matTableBuilt = false;
    CPlantSurfProp* s_matPlantPropLut[256] = { nullptr };

    // High-precision QPC integrated rolling 2D wind field state
    double s_prevWindQpcSec = -1.0;
    double s_windScrollX = 0.0;
    double s_windScrollY = 0.0;

    int s_lastRenderedTufts = 0;
    int s_lastActiveBatches = 0;

    // Forward declarations
    void __cdecl Hooked_PlantMgrRender();
    void __cdecl Hooked_DrawTriPlants(PPTriPlant* triPlants, int numTris, RpAtomic** modelTab, void* ltm);
    bool EnsureD3DResources(IDirect3DDevice9* device);
    void UpdateTrampleTrail(float timeSec, float outTramplePts[8 * 4]);
    void CollectBuildingGrass(const CVector& camPos, const CVector& camFwd);
    void RenderGrassBatches(IDirect3DDevice9* device);

    // =========================================================================
    // Deterministic SplitMix32 RNG
    // =========================================================================
    inline uint32_t HashSeed(uint32_t seed)
    {
        uint32_t z = seed + 0x9E3779B9u;
        z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13)) * 0xC2B2AE35u;
        z ^= (z >> 16);
        return z ? z : 1u;
    }

    inline uint32_t NextU32(uint32_t& s)
    {
        s += 0x9E3779B9u;
        uint32_t z = s;
        z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13)) * 0xC2B2AE35u;
        return z ^ (z >> 16);
    }

    inline float NextFloat01(uint32_t& s)
    {
        return static_cast<float>(NextU32(s) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
    }

    inline uint32_t HashTriangleCoords(const CVector& v1, const CVector& v2, const CVector& v3, uint32_t extra)
    {
        uint32_t h = 2166136261u ^ extra;
        const float coords[9] = { v1.x, v1.y, v1.z, v2.x, v2.y, v2.z, v3.x, v3.y, v3.z };
        for (int i = 0; i < 9; ++i)
        {
            int32_t q = static_cast<int32_t>(coords[i] * 20.0f);
            h ^= static_cast<uint32_t>(q);
            h *= 16777619u;
        }
        return HashSeed(h);
    }

    // =========================================================================
    // Texture Dictionary (grass.txd) Management
    // =========================================================================
    RwTexture* TextureCounterCallback(RwTexture* texture, void* data)
    {
        std::vector<std::string>* names = reinterpret_cast<std::vector<std::string>*>(data);
        if (texture && texture->name[0] != '\0')
        {
            names->push_back(texture->name);
        }
        return texture;
    }

    void EnsureCustomGrassTxd()
    {
        if (s_pCustomGrassTxd || s_txdLoadAttempted)
            return;

        s_txdLoadAttempted = true;
        std::string modDir = Config::GetModuleDir();
        std::string root = Config::GetGameRootDir();
        std::string paths[] = {
            modDir + "grass.txd",
            modDir + "EnhancedGrass\\grass.txd",
            modDir + "assets\\grass.txd",
            root + "EnhancedGrass\\grass.txd",
            root + "models\\grass\\grass.txd",
            root + "models\\grass.txd",
            root + "grass.txd"
        };

        for (const std::string& p : paths)
        {
            if (GetFileAttributesA(p.c_str()) == INVALID_FILE_ATTRIBUTES)
                continue;

            RwStream* stream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, p.c_str());
            if (stream)
            {
                if (RwStreamFindChunk(stream, rwID_TEXDICTIONARY, nullptr, nullptr))
                {
                    s_pCustomGrassTxd = RwTexDictionaryStreamRead(stream);
                }
                RwStreamClose(stream, nullptr);
            }
            if (s_pCustomGrassTxd)
            {
                std::vector<std::string> names;
                RwTexDictionaryForAllTextures(s_pCustomGrassTxd, TextureCounterCallback, &names);
                std::string listStr;
                for (size_t i = 0; i < names.size(); ++i)
                {
                    if (i > 0) listStr += ", ";
                    listStr += names[i];
                }
                LogInfo("Loaded custom grass.txd from '%s' (%zu textures: %s)", p.c_str(), names.size(), listStr.c_str());
                break;
            }
        }

        if (!s_pCustomGrassTxd)
        {
            LogInfo("WARNING: grass.txd not found or failed to read. Will fall back to vanilla grass textures.");
        }
    }

    // Resolve RwTexture* for slot (set 0..3, sub 0..3)
    RwTexture* GetSlotRwTexture(int slotIdx)
    {
        if (slotIdx < 0 || slotIdx >= 16)
            return nullptr;

        int set = (slotIdx >> 2) & 3;
        int sub = slotIdx & 3;

        RwTexture* vanillaTex = s_slotLastVanillaTex[slotIdx];
        if (!vanillaTex)
        {
            // PC_PlantSlotTextureTab[4] at 0x00C039E0
            RwTexture*** tabPtrs = reinterpret_cast<RwTexture***>(0x00C039E0);
            if (tabPtrs[set])
                vanillaTex = tabPtrs[set][sub];
        }

        if (Config::GetOwnTexture())
        {
            EnsureCustomGrassTxd();
            if (s_pCustomGrassTxd)
            {
                if (vanillaTex && vanillaTex->name[0] != '\0')
                {
                    RwTexture* customTex = RwTexDictionaryFindNamedTexture(s_pCustomGrassTxd, vanillaTex->name);
                    if (customTex && customTex->raster)
                        return customTex;
                }

                // Canonical GTA SA grass texture name fallback ("txgrass0_0" .. "txgrass1_3")
                static const char* const kCanonicalGrassNames[2][4] = {
                    { "txgrass0_0", "txgrass0_1", "txgrass0_2", "txgrass0_3" },
                    { "txgrass1_0", "txgrass1_1", "txgrass1_2", "txgrass1_3" }
                };
                RwTexture* fallbackTex = RwTexDictionaryFindNamedTexture(s_pCustomGrassTxd, kCanonicalGrassNames[set & 1][sub]);
                if (fallbackTex && fallbackTex->raster)
                    return fallbackTex;
            }
        }
        return vanillaTex;
    }

    // Bind texture to RenderWare stage 0
    inline void BindRwTextureStage0(RwTexture* tex)
    {
        typedef RwBool(__cdecl* tRwD3D9SetTexture)(RwTexture*, RwUInt32);
        reinterpret_cast<tRwD3D9SetTexture>(0x007FDE70)(tex, 0);
    }

    // =========================================================================
    // Mesh Generation (Unified Hierarchical Procedural 3D Tuft vs Cross Quad)
    // =========================================================================

    // Shared deterministic procedural tuft builder across all 3 LODs (single-wound, drawn with D3DCULL_NONE)
    bool BuildProceduralTuftMesh(
        IDirect3DDevice9* device,
        int slotIdx,
        UINT bladeCount,
        UINT segmentsPerBlade,
        float widthMul,
        float uWidthMul,
        GrassMeshSlot& outMesh)
    {
        outMesh.Release();

        const UINT vertsPerBlade = (segmentsPerBlade + 1u) * 2u;
        const UINT indicesPerBlade = segmentsPerBlade * 6u; // Single winding: 2 tris per segment
        const UINT kTotalVerts = bladeCount * vertsPerBlade;
        const UINT kTotalIndices = bladeCount * indicesPerBlade;

        if (FAILED(device->CreateVertexBuffer(kTotalVerts * sizeof(GrassVertex), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &outMesh.vb, nullptr)))
            return false;

        if (FAILED(device->CreateIndexBuffer(kTotalIndices * sizeof(uint16_t), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &outMesh.ib, nullptr)))
        {
            outMesh.Release();
            return false;
        }

        GrassVertex* vtx = nullptr;
        uint16_t* idx = nullptr;
        if (FAILED(outMesh.vb->Lock(0, 0, reinterpret_cast<void**>(&vtx), 0)) ||
            FAILED(outMesh.ib->Lock(0, 0, reinterpret_cast<void**>(&idx), 0)))
        {
            outMesh.Release();
            return false;
        }

        constexpr float kGoldenAngle = 2.39996323f;
        const uint32_t baseSeed = HashSeed(static_cast<uint32_t>(slotIdx) * 0x1EEFu + 0x51ED270Bu);

        const bool isDesertSlot = (slotIdx == 7);
        const float denom = static_cast<float>(std::max<UINT>(bladeCount, 1u));
        for (UINT b = 0; b < bladeCount; ++b)
        {
            uint32_t rng = HashSeed(baseSeed + b * 0x9E3779B9u);

            // Spread blades evenly across the full tuft footprint (or compact central crown for desert tussocks)
            const float rFrac = sqrtf((static_cast<float>(b) + 0.5f) / denom);
            const float radius = (isDesertSlot ? (0.04f + 0.24f * rFrac) : (0.14f + 0.74f * rFrac)) * (0.90f + 0.20f * NextFloat01(rng));
            const float angle = static_cast<float>(b) * kGoldenAngle + (NextFloat01(rng) - 0.5f) * 0.36f;
            const float dirX = cosf(angle);
            const float dirY = sinf(angle);
            const float rootX = dirX * radius;
            const float rootY = dirY * radius;

            const float bladeAngle = angle + 1.5707964f + (NextFloat01(rng) - 0.5f) * 0.95f;
            const float bladeHeight = 0.56f + NextFloat01(rng) * 0.30f;
            const float bladeHalfWidth = (0.30f + NextFloat01(rng) * 0.16f) * widthMul;
            const float bendDist = (isDesertSlot ? 0.08f : 0.14f) + NextFloat01(rng) * (isDesertSlot ? 0.12f : 0.20f);

            const float baseUWidth = 0.48f + NextFloat01(rng) * 0.22f;
            const float baseU0 = NextFloat01(rng) * (1.0f - baseUWidth);
            const float uCenter = baseU0 + 0.5f * baseUWidth;
            const float effUWidth = std::min(0.98f, baseUWidth * uWidthMul);
            const float u0 = isDesertSlot ? 0.02f : std::clamp(uCenter - 0.5f * effUWidth, 0.0f, 1.0f - effUWidth);
            const float u1 = isDesertSlot ? 0.98f : (u0 + effUWidth);

            const float edgeDx = cosf(bladeAngle) * 0.5f;
            const float edgeDy = sinf(bladeAngle) * 0.5f;
            const float totalBend = bendDist * bladeHeight;

            const UINT baseV = b * vertsPerBlade;
            for (UINT seg = 0; seg <= segmentsPerBlade; ++seg)
            {
                const float t = static_cast<float>(seg) / static_cast<float>(segmentsPerBlade);
                const float curve = (t > 0.0f) ? (sqrtf(t) * totalBend * t) : 0.0f;
                const float cx = rootX + dirX * curve;
                const float cy = rootY + dirY * curve;
                // Sink root cleanly (-0.08m) so card bottoms stay buried on slopes and road edges
                const float cz = t * bladeHeight - (1.0f - t) * 0.08f;

                const float w = (1.0f - t * 0.35f) * bladeHalfWidth;
                const float wx = w * edgeDx;
                const float wy = w * edgeDy;
                const float v = 1.0f - t;

                vtx[baseV + seg * 2 + 0] = { cx - wx, cy - wy, cz, u0, v };
                vtx[baseV + seg * 2 + 1] = { cx + wx, cy + wy, cz, u1, v };
            }

            const UINT baseI = b * indicesPerBlade;
            for (UINT seg = 0; seg < segmentsPerBlade; ++seg)
            {
                const uint16_t sv = static_cast<uint16_t>(baseV + seg * 2);
                uint16_t* p = &idx[baseI + seg * 6];
                p[0] = sv + 0; p[1] = sv + 2; p[2] = sv + 1;
                p[3] = sv + 1; p[4] = sv + 2; p[5] = sv + 3;
            }
        }

        outMesh.ib->Unlock();
        outMesh.vb->Unlock();

        outMesh.numVertices = kTotalVerts;
        outMesh.numPrimitives = kTotalIndices / 3;
        outMesh.opacityMul = 1.0f;
        outMesh.valid = true;
        return true;
    }

    // Unified Near+Mid Procedural 3D Tuft Mesh (6 fuller blades spread across full disk, 24 verts, 12 single-wound tris drawn 0..155m -> 3x lighter, lush carpet, ZERO pop!)
    bool BuildProceduralHighLodMesh(IDirect3DDevice9* device, int slotIdx, GrassMeshSlot& outMesh)
    {
        return BuildProceduralTuftMesh(device, slotIdx, 6, 1, 1.42f, 1.26f, outMesh);
    }

    // Reserved Mid-Far Tuft
    bool BuildProceduralLowLodMesh(IDirect3DDevice9* device, int slotIdx, GrassMeshSlot& outMesh)
    {
        return BuildProceduralTuftMesh(device, slotIdx, 4, 1, 1.50f, 1.28f, outMesh);
    }

    // Ultra-Far Tuft (3 core wide blades, 12 verts, 6 single-wound tris for 155m+ so distant hills stay smooth, never speckled)
    bool BuildProceduralUltraFarMesh(IDirect3DDevice9* device, int slotIdx, GrassMeshSlot& outMesh)
    {
        return BuildProceduralTuftMesh(device, slotIdx, 3, 1, 1.62f, 1.36f, outMesh);
    }

    // Classic 3-Quad High-LOD Mesh fallback (single-wound, drawn with D3DCULL_NONE)
    bool BuildCrossHighLodMesh(IDirect3DDevice9* device, int /*slotIdx*/, GrassMeshSlot& outMesh)
    {
        outMesh.Release();

        constexpr UINT kBladeCount = 3;
        constexpr UINT kTotalVerts = kBladeCount * 4;  // 12
        constexpr UINT kTotalIndices = kBladeCount * 6; // 18 (6 single-wound tris)

        if (FAILED(device->CreateVertexBuffer(kTotalVerts * sizeof(GrassVertex), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &outMesh.vb, nullptr)))
            return false;

        if (FAILED(device->CreateIndexBuffer(kTotalIndices * sizeof(uint16_t), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &outMesh.ib, nullptr)))
        {
            outMesh.Release();
            return false;
        }

        GrassVertex* vtx = nullptr;
        uint16_t* idx = nullptr;
        if (FAILED(outMesh.vb->Lock(0, 0, reinterpret_cast<void**>(&vtx), 0)) ||
            FAILED(outMesh.ib->Lock(0, 0, reinterpret_cast<void**>(&idx), 0)))
        {
            outMesh.Release();
            return false;
        }

        for (UINT b = 0; b < kBladeCount; ++b)
        {
            float ang = static_cast<float>(b) * (3.1415927f / 3.0f);
            float dx = cosf(ang) * 0.48f;
            float dy = sinf(ang) * 0.48f;
            float nx = -sinf(ang);
            float ny = cosf(ang);
            float rootShift = ((b & 1u) ? 0.08f : -0.08f);
            float topLean = ((b & 1u) ? 0.22f : -0.22f);

            UINT baseV = b * 4;
            vtx[baseV + 0] = { -dx + nx * rootShift, -dy + ny * rootShift, 0.0f, 0.0f, 1.0f };
            vtx[baseV + 1] = {  dx + nx * rootShift,  dy + ny * rootShift, 0.0f, 1.0f, 1.0f };
            vtx[baseV + 2] = { -dx * 1.18f + nx * topLean, -dy * 1.18f + ny * topLean, 0.96f, 0.0f, 0.0f };
            vtx[baseV + 3] = {  dx * 1.18f + nx * topLean,  dy * 1.18f + ny * topLean, 0.96f, 1.0f, 0.0f };

            uint16_t sv = static_cast<uint16_t>(baseV);
            uint16_t* p = &idx[b * 6];
            p[0] = sv + 0; p[1] = sv + 2; p[2] = sv + 1;
            p[3] = sv + 1; p[4] = sv + 2; p[5] = sv + 3;
        }

        outMesh.ib->Unlock();
        outMesh.vb->Unlock();

        outMesh.numVertices = kTotalVerts;
        outMesh.numPrimitives = kTotalIndices / 3;
        outMesh.opacityMul = 1.0f;
        outMesh.valid = true;
        return true;
    }

    // Single-wound crossed-card mesh for Mid-Far / Ultra-Far when natural 3D mode is disabled
    bool BuildCrossFarMesh(IDirect3DDevice9* device, UINT bladeCount, GrassMeshSlot& outMesh)
    {
        outMesh.Release();

        const UINT kTotalVerts = bladeCount * 4;
        const UINT kTotalIndices = bladeCount * 6; // Single winding (drawn with D3DCULL_NONE)

        if (FAILED(device->CreateVertexBuffer(kTotalVerts * sizeof(GrassVertex), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &outMesh.vb, nullptr)))
            return false;

        if (FAILED(device->CreateIndexBuffer(kTotalIndices * sizeof(uint16_t), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &outMesh.ib, nullptr)))
        {
            outMesh.Release();
            return false;
        }

        GrassVertex* vtx = nullptr;
        uint16_t* idx = nullptr;
        if (FAILED(outMesh.vb->Lock(0, 0, reinterpret_cast<void**>(&vtx), 0)) ||
            FAILED(outMesh.ib->Lock(0, 0, reinterpret_cast<void**>(&idx), 0)))
        {
            outMesh.Release();
            return false;
        }

        const float spanMul = (bladeCount <= 2) ? 1.15f : 1.0f;
        for (UINT b = 0; b < bladeCount; ++b)
        {
            float ang = static_cast<float>(b) * (3.1415927f / static_cast<float>(bladeCount));
            float dx = cosf(ang) * 0.48f * spanMul;
            float dy = sinf(ang) * 0.48f * spanMul;
            float nx = -sinf(ang);
            float ny = cosf(ang);
            float rootShift = ((b & 1u) ? 0.08f : -0.08f);
            float topLean = ((b & 1u) ? 0.22f : -0.22f);

            UINT baseV = b * 4;
            vtx[baseV + 0] = { -dx + nx * rootShift, -dy + ny * rootShift, 0.0f, 0.0f, 1.0f };
            vtx[baseV + 1] = {  dx + nx * rootShift,  dy + ny * rootShift, 0.0f, 1.0f, 1.0f };
            vtx[baseV + 2] = { -dx * 1.18f + nx * topLean, -dy * 1.18f + ny * topLean, 0.96f, 0.0f, 0.0f };
            vtx[baseV + 3] = {  dx * 1.18f + nx * topLean,  dy * 1.18f + ny * topLean, 0.96f, 1.0f, 0.0f };

            uint16_t sv = static_cast<uint16_t>(baseV);
            uint16_t* p = &idx[b * 6];
            p[0] = sv + 0; p[1] = sv + 2; p[2] = sv + 1;
            p[3] = sv + 1; p[4] = sv + 2; p[5] = sv + 3;
        }

        outMesh.ib->Unlock();
        outMesh.vb->Unlock();

        outMesh.numVertices = kTotalVerts;
        outMesh.numPrimitives = kTotalIndices / 3;
        outMesh.opacityMul = 1.0f;
        outMesh.valid = true;
        return true;
    }

    bool BuildCrossLowLodMesh(IDirect3DDevice9* device, int /*slotIdx*/, GrassMeshSlot& outMesh)
    {
        return BuildCrossFarMesh(device, 3, outMesh);
    }

    bool BuildCrossUltraFarMesh(IDirect3DDevice9* device, int /*slotIdx*/, GrassMeshSlot& outMesh)
    {
        return BuildCrossFarMesh(device, 2, outMesh);
    }

    bool EnsureD3DResources(IDirect3DDevice9* device)
    {
        if (!device)
            return false;

        if (!s_pVertexDecl)
        {
            const D3DVERTEXELEMENT9 decl[] = {
                { 0, 0,  D3DDECLTYPE_FLOAT3,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
                { 0, 12, D3DDECLTYPE_FLOAT2,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
                { 1, 0,  D3DDECLTYPE_FLOAT4,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
                { 1, 16, D3DDECLTYPE_FLOAT4,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2 },
                { 1, 32, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
                { 1, 36, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    1 },
                { 1, 40, D3DDECLTYPE_FLOAT4,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 3 },
                D3DDECL_END()
            };
            if (FAILED(device->CreateVertexDeclaration(decl, &s_pVertexDecl)))
            {
                LogInfo("ERROR: CreateVertexDeclaration failed");
                return false;
            }
        }

        if (!s_pVS)
        {
            if (FAILED(device->CreateVertexShader(reinterpret_cast<const DWORD*>(g_EnhancedGrassVS), &s_pVS)))
            {
                LogInfo("ERROR: CreateVertexShader failed");
                return false;
            }
        }

        if (!s_pPS)
        {
            if (FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(g_EnhancedGrassPS), &s_pPS)))
            {
                LogInfo("ERROR: CreatePixelShader failed");
                return false;
            }
        }

        if (!s_pFarVS)
        {
            if (FAILED(device->CreateVertexShader(reinterpret_cast<const DWORD*>(g_EnhancedGrassFarVS), &s_pFarVS)))
            {
                LogInfo("ERROR: CreateVertexShader(Far) failed");
                return false;
            }
        }

        if (!s_pFarPS)
        {
            if (FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(g_EnhancedGrassFarPS), &s_pFarPS)))
            {
                LogInfo("ERROR: CreatePixelShader(Far) failed");
                return false;
            }
        }

        const bool wantNatural = Config::GetNatural3DTuft();
        if (!s_highLodMeshes[0].valid || s_builtNaturalState != wantNatural)
        {
            LogInfo("Building procedural grass meshes (natural3D=%d)...", wantNatural ? 1 : 0);
            bool allOk = true;
            for (int i = 0; i < 16; ++i)
            {
                if (wantNatural)
                {
                    if (!BuildProceduralHighLodMesh(device, i, s_highLodMeshes[i])) allOk = false;
                    if (!BuildProceduralLowLodMesh(device, i, s_lowLodMeshes[i])) allOk = false;
                    if (!BuildProceduralUltraFarMesh(device, i, s_ultraFarMeshes[i])) allOk = false;
                }
                else
                {
                    if (!BuildCrossHighLodMesh(device, i, s_highLodMeshes[i])) allOk = false;
                    if (!BuildCrossLowLodMesh(device, i, s_lowLodMeshes[i])) allOk = false;
                    if (!BuildCrossUltraFarMesh(device, i, s_ultraFarMeshes[i])) allOk = false;
                }
            }
            s_builtNaturalState = wantNatural;
            LogInfo("Mesh construction %s (all 16 slots)", allOk ? "SUCCESS" : "FAILED for some slots");
        }

        return s_pVertexDecl && s_pVS && s_pPS && s_pFarVS && s_pFarPS && s_highLodMeshes[0].valid;
    }

    bool EnsureInstanceVB(IDirect3DDevice9* device, UINT capacity)
    {
        if (s_pInstanceVB && s_instanceVBCapacity >= capacity)
            return true;

        if (s_pInstanceVB)
        {
            s_pInstanceVB->Release();
            s_pInstanceVB = nullptr;
            s_instanceVBCapacity = 0;
            s_instanceVBCursor = 0;
        }

        // Dynamic ring buffer (1 MB default; uses D3DLOCK_NOOVERWRITE and only DISCARDs on wrap)
        UINT newCap = std::max(capacity + 4096u, 32768u);
        UINT sizeBytes = newCap * sizeof(GrassInstance);

        if (FAILED(device->CreateVertexBuffer(
            sizeBytes,
            D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
            0,
            D3DPOOL_DEFAULT,
            &s_pInstanceVB,
            nullptr)))
        {
            LogInfo("ERROR: CreateVertexBuffer failed for instance buffer (size=%u bytes)", sizeBytes);
            return false;
        }

        s_instanceVBCapacity = newCap;
        s_instanceVBCursor = 0;
        return true;
    }

    // =========================================================================
    // Instance Generation on Triangles
    // =========================================================================
    void GenerateTriangleInstances(
        const CVector& v1,
        const CVector& v2,
        const CVector& v3,
        float scaleXY,
        float scaleZ,
        float scaleVarXY,
        float scaleVarZ,
        RwRGBA rgba,
        uint8_t intensity,
        uint8_t intensityVar,
        float dayPre,
        float nightPre,
        uint32_t seed,
        int count,
        std::vector<GrassInstance>& outList)
    {
        if (count <= 0)
            return;

        float e1x = v2.x - v1.x, e1y = v2.y - v1.y, e1z = v2.z - v1.z;
        float e2x = v3.x - v1.x, e2y = v3.y - v1.y, e2z = v3.z - v1.z;
        float e3x = v3.x - v2.x, e3y = v3.y - v2.y;
        float nx = e1y * e2z - e1z * e2y;
        float ny = e1z * e2x - e1x * e2z;
        float nz = e1x * e2y - e1y * e2x;
        float nLen = sqrtf(nx * nx + ny * ny + nz * nz);

        // Clamp tuft width on narrow roadside/curb triangles so grass never overhangs sidewalks
        float l1 = sqrtf(e1x * e1x + e1y * e1y);
        float l2 = sqrtf(e2x * e2x + e2y * e2y);
        float l3 = sqrtf(e3x * e3x + e3y * e3y);
        float minEdge = std::min({ l1, l2, l3 });
        float triMaxW = std::clamp(minEdge * 0.65f + 0.45f, 0.90f, 3.60f);

        float tiltX = 0.0f;
        float tiltY = 0.0f;
        float packedTerrainN = 0.0f;
        float slopeHeight = 1.0f;
        if (nLen > 0.0001f)
        {
            nx /= nLen; ny /= nLen; nz /= nLen;
            if (nz < 0.0f) { nx = -nx; ny = -ny; nz = -nz; }

            const int qx = static_cast<int>(std::clamp(nx, -1.0f, 1.0f) * 100.0f + 0.5f) + 100;
            const int qy = static_cast<int>(std::clamp(ny, -1.0f, 1.0f) * 100.0f + 0.5f) + 100;
            packedTerrainN = static_cast<float>(qx * 256 + qy) + 1024.0f;

            const float cosMax = cosf(std::clamp(Config::GetMaxSlope(), 15.0f, 89.0f) * (3.14159265f / 180.0f));
            const float slopeFactor = std::clamp((nz - cosMax) / std::max(0.08f, 1.0f - cosMax), 0.0f, 1.0f);
            slopeHeight = 0.56f + 0.44f * slopeFactor;

            if (Config::GetSlope() && nz > 0.05f)
            {
                float slopeAngleDeg = acosf(std::clamp(nz, -1.0f, 1.0f)) * (180.0f / 3.14159265f);
                if (slopeAngleDeg <= Config::GetMaxSlope())
                {
                    float factor = Config::GetSlopeTilt() * (1.0f - nz);
                    tiltX = nx * factor;
                    tiltY = ny * factor;
                }
            }
        }

        const float cfgWidth = Config::GetWidth();
        const float cfgHeight = Config::GetHeight();
        const float cfgWidthVar = Config::GetWidthVariation();

        uint32_t rng = seed ? seed : 0x12345678u;

        const size_t neededCap = outList.size() + static_cast<size_t>(count);
        if (outList.capacity() < neededCap)
            outList.reserve(std::max(outList.capacity() * 2u, neededCap));

        for (int i = 0; i < count; ++i)
        {
            float r1 = NextFloat01(rng);
            float r2 = NextFloat01(rng);
            float sqrtR1 = sqrtf(r1);
            float b0 = 1.0f - sqrtR1;
            float b1 = r2 * sqrtR1;
            float b2 = 1.0f - b0 - b1;

            float px = b0 * v1.x + b1 * v2.x + b2 * v3.x;
            float py = b0 * v1.y + b1 * v2.y + b2 * v3.y;
            float pz = b0 * v1.z + b1 * v2.z + b2 * v3.z;

            float baseW = std::clamp(scaleXY + NextFloat01(rng) * scaleVarXY, 0.45f, 3.60f);
            float rawW = baseW * (0.40f * std::max(0.25f, cfgWidth)) * (0.85f + NextFloat01(rng) * 0.35f * cfgWidthVar);
            float wScale = std::clamp(rawW, std::max(0.45f, scaleXY * 0.45f), std::min(triMaxW, 2.25f));

            float rawH = (std::max(0.16f, scaleZ) + NextFloat01(rng) * scaleVarZ) * cfgHeight * slopeHeight;
            float hScale = std::clamp(rawH, 0.22f, 0.92f);

            int instI = static_cast<int>(intensity) + static_cast<int>(NextFloat01(rng) * static_cast<float>(intensityVar));
            instI = std::clamp(instI, 0, 255);

            int r = std::clamp((static_cast<int>(rgba.red)   * instI) >> 8, 0, 255);
            int g = std::clamp((static_cast<int>(rgba.green) * instI) >> 8, 0, 255);
            int b = std::clamp((static_cast<int>(rgba.blue)  * instI) >> 8, 0, 255);

            uint8_t sR = static_cast<uint8_t>(NextFloat01(rng) * 255.0f);
            uint8_t sG = static_cast<uint8_t>(NextFloat01(rng) * 255.0f);
            uint8_t sB = static_cast<uint8_t>(NextFloat01(rng) * 255.0f);
            uint8_t sA = static_cast<uint8_t>(NextFloat01(rng) * 255.0f);

            float rPhase = NextFloat01(rng) * 6.2831855f;
            float normIdx = (count > 1) ? (static_cast<float>(i) / static_cast<float>(count - 1)) : 0.0f;
            uint8_t instAlpha = rgba.alpha ? rgba.alpha : 255;

            GrassInstance inst;
            inst.posX = px;
            inst.posY = py;
            inst.posZ = pz;
            inst.widthScale = wScale;
            inst.heightScale = hScale;
            inst.slopeTiltX = tiltX;
            inst.slopeTiltY = tiltY;
            inst.phase = rPhase;
            inst.seedColor = D3DCOLOR_ARGB(sA, sR, sG, sB);
            inst.tintAndAlpha = D3DCOLOR_ARGB(instAlpha, r, g, b);
            inst.dayPre = dayPre;
            inst.normalizedIndex = normIdx;
            inst.nightPre = nightPre;
            inst.pad0 = packedTerrainN;

            outList.push_back(inst);
        }
    }

    // =========================================================================
    // Slot Index Resolution
    // =========================================================================
    int FindPlantSlotIndex(RpAtomic** modelTab, uint16_t modelId, RwTexture* tex)
    {
        // 1. Always match texture first against PC_PlantSlotTextureTab[4] (0x00C039E0)
        //    so UVoff texture slots (e.g. txgrass0_1) are never collapsed to modelId & 3 (0).
        if (tex)
        {
            RwTexture*** texSlotTabs = reinterpret_cast<RwTexture***>(0x00C039E0);
            for (int set = 0; set < 4; ++set)
            {
                if (!texSlotTabs[set])
                    continue;
                for (int t = 0; t < 4; ++t)
                {
                    if (texSlotTabs[set][t] == tex)
                        return (set << 2) | t;
                }
            }

            // Fallback name match for "txgrass<set>_<sub>"
            if (_strnicmp(tex->name, "txgrass", 7) == 0 && tex->name[7] >= '0' && tex->name[7] <= '3' && tex->name[8] == '_' && tex->name[9] >= '0' && tex->name[9] <= '3')
            {
                int set = tex->name[7] - '0';
                int sub = tex->name[9] - '0';
                return (set << 2) | sub;
            }
        }

        int sub = modelId & 3;

        // 2. Fallback: CPlantMgr model tab pointers at 0x00C1BEC8
        RpAtomic*** mgrTabs = reinterpret_cast<RpAtomic***>(0x00C1BEC8);
        for (int set = 0; set < 4; ++set)
        {
            if (mgrTabs[set] == modelTab)
                return (set << 2) | sub;
        }

        // 3. Fallback: PC_PlantModelSlotTab[4] at 0x00C039F0
        RpAtomic*** modelSlotTabs = reinterpret_cast<RpAtomic***>(0x00C039F0);
        for (int set = 0; set < 4; ++set)
        {
            if (modelSlotTabs[set] == modelTab)
                return (set << 2) | sub;
        }

        return sub;
    }

    // =========================================================================
    // Collision-Based Far Grass Processing
    // =========================================================================
    inline CVector UncompressColVertex(const CompressedVector& v)
    {
        return CVector(
            static_cast<float>(v.x) / 128.0f,
            static_cast<float>(v.y) / 128.0f,
            static_cast<float>(v.z) / 128.0f);
    }

    bool SurfaceCreatesPlants(uint8_t surfaceType)
    {
        typedef bool(__thiscall* tCreatesPlants)(void*, uint32_t);
        tCreatesPlants fn = reinterpret_cast<tCreatesPlants>(0x0055E9D0);
        return fn(reinterpret_cast<void*>(0x00B79538), static_cast<uint32_t>(surfaceType));
    }

    CPlantSurfProp* GetSurfacePlantProp(uint8_t surfaceType)
    {
        if (surfaceType >= 178)
            return nullptr;
        CPlantSurfProp** tab = reinterpret_cast<CPlantSurfProp**>(0x00C38070);
        return tab[surfaceType];
    }

    inline CVector TransformByEntity(CEntity* entity, const CVector& localPt)
    {
        if (entity->m_matrix)
            return *entity->m_matrix * localPt;

        const CSimpleTransform& tr = entity->m_placement;
        const float c = cosf(tr.m_fHeading);
        const float s = sinf(tr.m_fHeading);
        return CVector(
            tr.m_vPosn.x + c * localPt.x - s * localPt.y,
            tr.m_vPosn.y + s * localPt.x + c * localPt.y,
            tr.m_vPosn.z + localPt.z);
    }

    CPlantSurfProp s_fallbackLushProp = {};
    CPlantSurfProp s_fallbackDryProp = {};

    static inline bool IsPureSandSurface(uint8_t mat)
    {
        // Deep sand dunes, ocean beach sand, dense beach sand -> NO grass should ever grow on clean sand dunes or ocean beaches!
        return (mat == 28 || // SURFACE_SAND_DEEP
                mat == 33 || // SURFACE_SAND_BEACH
                mat == 34 || // SURFACE_CONCRETE_BEACH
                mat == 74 || // SURFACE_P_SAND
                mat == 75 || // SURFACE_P_SAND_DENSE
                mat == 79);  // SURFACE_P_SANDBEACH
    }

    static inline bool IsDesertSurface(uint8_t mat)
    {
        // True arid desert terrain (Las Venturas / Bone County sand & desert rocks)
        return (mat == 29 || // SURFACE_SAND_MEDIUM
                mat == 30 || // SURFACE_SAND_COMPACT
                mat == 31 || // SURFACE_SAND_ARID
                mat == 32 || // SURFACE_SAND_MORE
                mat == 76 || // SURFACE_P_SAND_ARID
                mat == 77 || // SURFACE_P_SAND_COMPACT
                mat == 78 || // SURFACE_P_SAND_ROCKY
                mat == 86 || // SURFACE_P_ROADSIDEDES (Roadside Desert in Las Venturas)
                mat == 131); // SURFACE_P_DESERTROCKS
    }

    static inline bool IsFarmOrDryGrassSurface(uint8_t mat)
    {
        // Farms, cornfields, dry countryside pastures, dry weeds & dry forest floors
        return (mat == 40 || // SURFACE_CORNFIELD
                mat == 145|| // SURFACE_P_CORNFIELD
                mat == 12 || // SURFACE_GRASS_SHORT_DRY
                mat == 13 || // SURFACE_GRASS_MEDIUM_DRY
                mat == 14 || // SURFACE_GRASS_LONG_DRY
                mat == 82 || // SURFACE_P_GRASS_DRY
                mat == 113|| // SURFACE_P_BUSHYDRY
                mat == 116|| // SURFACE_P_GRASSDRYTALL
                mat == 119|| // SURFACE_P_GRASSBRNMIX
                mat == 124|| // SURFACE_P_DIRTWEEDS
                mat == 125|| // SURFACE_P_GRASSWEEDS
                mat == 132); // SURFACE_P_FORRESTDRY
    }

    bool HasActivePlants(const CPlantSurfProp* p)
    {
        if (!p)
            return false;
        for (int i = 0; i < 3; ++i)
        {
            if (p->m_PlantData[i].m_nModelID != 0xFFFF && p->m_PlantData[i].m_fDensity > 0.0001f)
                return true;
        }
        return false;
    }

    void EnsureMaterialLutBuilt()
    {
        if (s_matTableBuilt)
            return;

        for (int m = 0; m < 256; ++m)
        {
            uint8_t mat = static_cast<uint8_t>(m);
            if (IsPureSandSurface(mat))
            {
                s_matPlantPropLut[m] = nullptr;
                continue;
            }
            CPlantSurfProp* prop = SurfaceCreatesPlants(mat) ? GetSurfacePlantProp(mat) : nullptr;
            s_matPlantPropLut[m] = HasActivePlants(prop) ? prop : nullptr;
        }

        // Seed fallback templates for GTA SA eSurfaceType grass surfaces left empty in plants.dat (MEADOW, GOLFGRASS, STEEP_SLIDYGRASS, PARKGRASS, etc.)
        const CPlantSurfProp* lushTmpl = s_matPlantPropLut[10] ? s_matPlantPropLut[10] : s_matPlantPropLut[9];
        if (lushTmpl)
        {
            s_fallbackLushProp = *lushTmpl;
        }
        else
        {
            s_fallbackLushProp.m_nPlantSlotID = 0;
            for (int i = 0; i < 3; ++i)
            {
                s_fallbackLushProp.m_PlantData[i].m_nModelID = (i < 2) ? static_cast<uint16_t>(i) : 0xFFFFu;
                s_fallbackLushProp.m_PlantData[i].m_nTextureID = 1;
                s_fallbackLushProp.m_PlantData[i].m_rgbaColor = { 196, 212, 132, 46 };
                s_fallbackLushProp.m_PlantData[i].m_nIntensity = 155;
                s_fallbackLushProp.m_PlantData[i].m_nIntensityVar = 50;
                s_fallbackLushProp.m_PlantData[i].m_fScaleXY = 1.0f;
                s_fallbackLushProp.m_PlantData[i].m_fScaleZ = 0.42f;
                s_fallbackLushProp.m_PlantData[i].m_fScaleVarXY = 1.2f;
                s_fallbackLushProp.m_PlantData[i].m_fScaleVarZ = 0.45f;
                s_fallbackLushProp.m_PlantData[i].m_fDensity = (i == 0) ? 0.12f : ((i == 1) ? 0.08f : 0.0f);
                s_fallbackLushProp.m_PlantData[i].m_fWindBendScale = 2.0f;
                s_fallbackLushProp.m_PlantData[i].m_fWindBendVar = 2.0f;
            }
        }

        const CPlantSurfProp* dryTmpl = s_matPlantPropLut[13] ? s_matPlantPropLut[13] : s_matPlantPropLut[12];
        if (dryTmpl)
        {
            s_fallbackDryProp = *dryTmpl;
        }
        else
        {
            s_fallbackDryProp = s_fallbackLushProp;
            s_fallbackDryProp.m_nPlantSlotID = 1;
        }
        // Use warm golden straw / desert sage color & natural brightness instead of dark muddy brown
        for (int i = 0; i < 3; ++i)
        {
            s_fallbackDryProp.m_PlantData[i].m_rgbaColor = { 235, 218, 165, 46 };
            s_fallbackDryProp.m_PlantData[i].m_nIntensity = 185;
            s_fallbackDryProp.m_PlantData[i].m_nIntensityVar = 30;
        }

        static const uint8_t kLushFallbackMats[] = {
            9, 10, 11, 15, 16, 19, 20, 22, 23,
            80, 81, 83, 84, 85, 87,
            115, 117, 118, 120, 121, 122, 133,
            146, 147, 148, 149, 150, 151, 152, 153, 160
        };
        static const uint8_t kDryFallbackMats[] = {
            12, 13, 14, 17, 82, 110, 111, 112, 113, 114, 116, 119, 124, 125
        };

        int addedCount = 0;
        for (uint8_t mat : kLushFallbackMats)
        {
            if (!s_matPlantPropLut[mat])
            {
                s_matPlantPropLut[mat] = &s_fallbackLushProp;
                ++addedCount;
            }
        }
        for (uint8_t mat : kDryFallbackMats)
        {
            if (!s_matPlantPropLut[mat])
            {
                s_matPlantPropLut[mat] = &s_fallbackDryProp;
                ++addedCount;
            }
        }

        s_matTableBuilt = true;
        LogInfo("Material LUT built: added %d fallback GTA SA grass surfaces", addedCount);
    }

    bool BuildBuildingGrassCacheStep(CBuilding* building, BuildingGrassCache& cache, const GeomConfigSnapshot& cfgSnap,
                                     LONGLONG deadlineQpc, int& outTrisProcessed)
    {
        __try
        {
            EnsureMaterialLutBuilt();

            if (!building || cache.modelIndex < 0)
            {
                cache.complete = true;
                return true;
            }

            CBaseModelInfo* mi = CModelInfo::GetModelInfo(cache.modelIndex);
            CColModel* colModel = mi ? mi->m_pColModel : nullptr;
            if (!colModel || !colModel->m_pColData)
            {
                cache.complete = true;
                return true;
            }

            CCollisionData* colData = colModel->m_pColData;
            const int numTris = static_cast<int>(colData->m_nNumTriangles);
            if (numTris <= 0 || !colData->m_pTriangles || !colData->m_pVertices)
            {
                cache.complete = true;
                return true;
            }

            if (cache.nextTriIdx == 0)
            {
                cache.hasColLoaded = true;
                cache.colModel = colModel;
                cache.totalTris = numTris;

                bool anyGrassSurface = false;
                for (int t = 0; t < numTris; ++t)
                {
                    if (s_matPlantPropLut[colData->m_pTriangles[t].m_nMaterial])
                    {
                        anyGrassSurface = true;
                        break;
                    }
                }

                if (cache.modelIndex < kMaxCachedModelId)
                {
                    s_modelColPtr[cache.modelIndex] = colModel;
                    s_modelHasGrass[cache.modelIndex] = anyGrassSurface ? 1 : -1;
                }
                if (!anyGrassSurface)
                {
                    cache.complete = true;
                    return true;
                }

                cache.center = TransformByEntity(building, colModel->m_boundSphere.m_vecCenter);
                cache.radius = colModel->m_boundSphere.m_fRadius;
                cache.instances.reserve(std::min(numTris * 64, 32768));
                cache.batches.reserve(std::min(numTris, 256));
            }

            const float densityMul = std::clamp(cfgSnap.density, 0.25f, 4.0f) * 1.55f;
            const int startTri = cache.nextTriIdx;
            constexpr size_t kMaxInstancesPerBuilding = 98304u;

            for (int t = startTri; t < numTris; ++t)
            {
                if (cache.instances.size() >= kMaxInstancesPerBuilding)
                {
                    cache.nextTriIdx = numTris;
                    cache.complete = true;
                    return true;
                }

                const CColTriangle& tri = colData->m_pTriangles[t];
                const uint8_t mat = tri.m_nMaterial;

                CPlantSurfProp* prop = s_matPlantPropLut[mat];
                if (!prop || IsPureSandSurface(mat))
                {
                    ++outTrisProcessed;
                    continue;
                }

                const CVector localV1 = UncompressColVertex(colData->m_pVertices[tri.m_nVertA]);
                const CVector localV2 = UncompressColVertex(colData->m_pVertices[tri.m_nVertB]);
                const CVector localV3 = UncompressColVertex(colData->m_pVertices[tri.m_nVertC]);

                const CVector v1 = TransformByEntity(building, localV1);
                const CVector v2 = TransformByEntity(building, localV2);
                const CVector v3 = TransformByEntity(building, localV3);

                const float e1x = v2.x - v1.x, e1y = v2.y - v1.y, e1z = v2.z - v1.z;
                const float e2x = v3.x - v1.x, e2y = v3.y - v1.y, e2z = v3.z - v1.z;
                const float cx = e1y * e2z - e1z * e2y;
                const float cy = e1z * e2x - e1x * e2z;
                const float cz = e1x * e2y - e1y * e2x;
                const float area = 0.5f * sqrtf(cx * cx + cy * cy + cz * cz);
                if (area < 0.20f)
                {
                    ++outTrisProcessed;
                    continue;
                }

                const float dayPre = static_cast<float>(tri.m_nLight & 0x0Fu) * (1.0f / 30.0f);
                const float nightPre = static_cast<float>((tri.m_nLight >> 4) & 0x0Fu) * (1.0f / 30.0f);
                const uint16_t setId = prop->m_nPlantSlotID & 3;

                // Moderate 4-way split on large terrain triangles (depth < 2 prevents slice blowup while smoothing LOD transitions)
                auto emitSubTriangle = [&](auto& self, const CVector& sv1, const CVector& sv2, const CVector& sv3, float subArea, int depth, uint32_t subTag) -> void
                {
                    if (cache.instances.size() >= kMaxInstancesPerBuilding)
                        return;

                    if (subArea > 110.0f && depth < 2)
                    {
                        const CVector m12((sv1.x + sv2.x) * 0.5f, (sv1.y + sv2.y) * 0.5f, (sv1.z + sv2.z) * 0.5f);
                        const CVector m23((sv2.x + sv3.x) * 0.5f, (sv2.y + sv3.y) * 0.5f, (sv2.z + sv3.z) * 0.5f);
                        const CVector m31((sv3.x + sv1.x) * 0.5f, (sv3.y + sv1.y) * 0.5f, (sv3.z + sv1.z) * 0.5f);
                        const float quarterArea = subArea * 0.25f;
                        self(self, sv1, m12, m31, quarterArea, depth + 1, subTag * 4u + 0u);
                        self(self, m12, sv2, m23, quarterArea, depth + 1, subTag * 4u + 1u);
                        self(self, m31, m23, sv3, quarterArea, depth + 1, subTag * 4u + 2u);
                        self(self, m12, m23, m31, quarterArea, depth + 1, subTag * 4u + 3u);
                        return;
                    }

                    const CVector center(
                        (sv1.x + sv2.x + sv3.x) * 0.33333334f,
                        (sv1.y + sv2.y + sv3.y) * 0.33333334f,
                        (sv1.z + sv2.z + sv3.z) * 0.33333334f);

                    const float d1Sq = (sv1.x - center.x) * (sv1.x - center.x) + (sv1.y - center.y) * (sv1.y - center.y) + (sv1.z - center.z) * (sv1.z - center.z);
                    const float d2Sq = (sv2.x - center.x) * (sv2.x - center.x) + (sv2.y - center.y) * (sv2.y - center.y) + (sv2.z - center.z) * (sv2.z - center.z);
                    const float d3Sq = (sv3.x - center.x) * (sv3.x - center.x) + (sv3.y - center.y) * (sv3.y - center.y) + (sv3.z - center.z) * (sv3.z - center.z);
                    const float triRadius = sqrtf(std::max({ d1Sq, d2Sq, d3Sq }));

                    const uint32_t triSeed = HashTriangleCoords(sv1, sv2, sv3, static_cast<uint32_t>(t * 131 + mat) ^ subTag);

                    const bool isDesert = IsDesertSurface(mat);
                    const bool isFarmDry = !isDesert && IsFarmOrDryGrassSurface(mat);
                    const bool isCornfield = (mat == 40 || mat == 145);
                    // 3 distinct biome densities:
                    // - True desert (Las Venturas / Bone County): sparse compact desert scrub tussocks
                    // - Farms / dry pastures: natural golden-dry wheat/pasture grass
                    // - Lush meadows / hills / parks: full rich green meadow carpet
                    const float surfaceDensityFactor = isDesert ? 0.032f : (isFarmDry ? (isCornfield ? 0.90f : 0.60f) : 1.0f);

                    for (int pIdx = 0; pIdx < 3; ++pIdx)
                    {
                        const CPlantSurfPropPlantData& pd = prop->m_PlantData[pIdx];
                        if (pd.m_nModelID == 0xFFFF || pd.m_fDensity <= 0.0001f)
                            continue;

                        const uint32_t subSeed = triSeed ^ static_cast<uint32_t>(pIdx * 0x9E3779B9u);
                        uint32_t countRng = subSeed;
                        const float exactCount = subArea * pd.m_fDensity * densityMul * surfaceDensityFactor;
                        int numPlants = static_cast<int>(floorf(exactCount));
                        if (NextFloat01(countRng) < (exactCount - static_cast<float>(numPlants)))
                            ++numPlants;
                        if (numPlants <= 0)
                            continue;
                        numPlants = std::min(numPlants, 768);

                        RwRGBA plantColor = pd.m_rgbaColor;
                        uint8_t plantIntensity = pd.m_nIntensity;
                        if (isDesert)
                        {
                            plantColor = { 210, 194, 146, pd.m_rgbaColor.alpha };
                            if (plantIntensity < 165) plantIntensity = 175;
                        }
                        else if (isFarmDry)
                        {
                            plantColor = { 232, 214, 154, pd.m_rgbaColor.alpha };
                            if (plantIntensity < 170) plantIntensity = 185;
                        }

                        const float scaleXYMul = isDesert ? 0.58f : 1.0f;
                        const float scaleZMul  = isDesert ? 0.65f : (isCornfield ? 1.15f : 1.0f);

                        const uint32_t startOff = static_cast<uint32_t>(cache.instances.size());
                        GenerateTriangleInstances(
                            sv1, sv2, sv3,
                            pd.m_fScaleXY * scaleXYMul,
                            pd.m_fScaleZ  * scaleZMul,
                            pd.m_fScaleVarXY,
                            pd.m_fScaleVarZ,
                            plantColor,
                            plantIntensity,
                            pd.m_nIntensityVar,
                            dayPre,
                            nightPre,
                            subSeed,
                            numPlants,
                            cache.instances);

                        const uint32_t added = static_cast<uint32_t>(cache.instances.size()) - startOff;
                        if (added > 0)
                        {
                            CachedTriBatch tb;
                            tb.center = center;
                            tb.radius = triRadius;
                            tb.offset = startOff;
                            tb.count = added;
                            if (isDesert)
                                tb.slotIdx = 7; // txgrass1_3 (Mojave desert scrub tussock)
                            else if (isFarmDry)
                                tb.slotIdx = 4; // txgrass1_0 (Golden sun-dried farm/pasture grass)
                            else
                                tb.slotIdx = static_cast<int>((setId << 2) | (pd.m_nTextureID & 3));
                            cache.batches.push_back(tb);
                        }
                    }
                };

                emitSubTriangle(emitSubTriangle, v1, v2, v3, area, 0, 1u);
                ++outTrisProcessed;

                if (((t - startTri) & 3) == 3 || area > 80.0f)
                {
                    LARGE_INTEGER qpcNow = {};
                    QueryPerformanceCounter(&qpcNow);
                    if (qpcNow.QuadPart >= deadlineQpc)
                    {
                        cache.nextTriIdx = t + 1;
                        return false;
                    }
                }
            }

            cache.nextTriIdx = numTris;
            cache.complete = true;
            return true;
        }
        __except(EXCEPTION_EXECUTE_HANDLER)
        {
            cache.batches.clear();
            cache.instances.clear();
            cache.complete = true;
            return true;
        }
    }

    int32_t AllocCacheSlot(uint32_t poolSlot, CBuilding* entity, CColModel* col, const GeomConfigSnapshot& snap)
    {
        int32_t idx = -1;
        if (!s_freeCacheSlots.empty())
        {
            idx = s_freeCacheSlots.back();
            s_freeCacheSlots.pop_back();
            s_grassCaches[idx].Reset(poolSlot, entity, col, snap);
        }
        else
        {
            idx = static_cast<int32_t>(s_grassCaches.size());
            s_grassCaches.emplace_back();
            s_grassCaches.back().Reset(poolSlot, entity, col, snap);
        }
        s_slotToCache[poolSlot] = idx;
        ++s_activeCacheCount;
        return idx;
    }

    void FreeCacheSlot(int32_t idx)
    {
        BuildingGrassCache& c = s_grassCaches[idx];
        if (!c.active)
            return;
        if (c.poolSlot < s_slotToCache.size() && s_slotToCache[c.poolSlot] == idx)
            s_slotToCache[c.poolSlot] = -1;
        c.active = false;
        c.entityPtr = nullptr;
        c.batches.clear();
        c.instances.clear();
        if (c.instances.capacity() > 1024)
        {
            std::vector<GrassInstance>().swap(c.instances);
            std::vector<CachedTriBatch>().swap(c.batches);
        }
        s_freeCacheSlots.push_back(idx);
        if (s_activeCacheCount > 0)
            --s_activeCacheCount;
    }

    struct PendingBuildItem
    {
        int poolIdx;
        int32_t cacheIdx;
        float distSq;
        CBuilding* b;
        CColModel* col;
    };

    static int s_poolScanCursor = 0;
    static float s_lastScanCamX = 0.0f;
    static float s_lastScanCamY = 0.0f;
    static float s_lastScanCamZ = 0.0f;
    static bool s_hasLastScanCam = false;
    static int s_lastScanArea = -1;
    static GeomConfigSnapshot s_lastScanSnap = {};
    static bool s_hasLastScanSnap = false;

    void CollectBuildingGrass(const CVector& camPos, const CVector& camFwd)
    {
        __try
        {
            CPool<CBuilding>* buildingPool = CPools::ms_pBuildingPool;
            if (!buildingPool || !buildingPool->m_pObjects || !buildingPool->m_byteMap || buildingPool->m_nSize <= 0)
                return;

            EnsureMaterialLutBuilt();

            static LARGE_INTEGER s_freq = {};
            if (s_freq.QuadPart == 0)
                QueryPerformanceFrequency(&s_freq);
            const double invFreqMs = (s_freq.QuadPart > 0) ? (1000.0 / static_cast<double>(s_freq.QuadPart)) : 0.0;

            LARGE_INTEGER tStart = {};
            QueryPerformanceCounter(&tStart);

            const float maxDist = Config::GetFarGrass() ? std::max(85.0f, Config::GetFarDistance()) : 60.0f;
            const float cacheHorizon = maxDist + 180.0f;
            const float farFadePivot = std::max(155.0f, 96.0f + 32.0f * sqrtf(std::clamp(Config::GetFarDensity(), 0.20f, 8.0f)));
            const GeomConfigSnapshot curSnap = GeomConfigSnapshot::Capture();

            // Extract 5-plane camera frustum from live RenderWare View*Proj matrix to cull off-screen grass
            FrustumPlanes frustum;
            const D3DXMATRIX& matView = *reinterpret_cast<const D3DXMATRIX*>(0x00C9BC80);
            const D3DXMATRIX& matProj = *reinterpret_cast<const D3DXMATRIX*>(0x008E2458);
            if (fabsf(matProj._11) > 0.01f && fabsf(matProj._22) > 0.01f && fabsf(matProj._34) > 0.01f)
            {
                D3DXMATRIX matVP;
                D3DXMatrixMultiply(&matVP, &matView, &matProj);
                frustum.ExtractFromRowMajorVP(matVP);
            }

            const uint32_t curFrame = CTimer::m_FrameCounter;
            const int poolSize = buildingPool->m_nSize;
            if (static_cast<int>(s_slotToCache.size()) < poolSize)
                s_slotToCache.resize(poolSize, -1);

            static std::vector<PendingBuildItem> s_pendingBuilds;
            s_pendingBuilds.clear();

            auto emitCacheBatches = [&](int32_t cacheIdx, const BuildingGrassCache& cache)
            {
                if (cache.batches.empty())
                    return;

                const float cdx = cache.center.x - camPos.x;
                const float cdy = cache.center.y - camPos.y;
                const float cdz = cache.center.z - camPos.z;
                const float cDistSq = cdx * cdx + cdy * cdy + cdz * cdz;
                const float cMaxDist = maxDist + cache.radius;
                if (cDistSq > cMaxDist * cMaxDist)
                    return;

                if (frustum.valid)
                {
                    if (!frustum.IntersectsSphere(cache.center, cache.radius + 4.0f))
                        return;
                }
                else
                {
                    const float cDot = cdx * camFwd.x + cdy * camFwd.y + cdz * camFwd.z;
                    if (cDot < -(cache.radius * 1.35f + 35.0f))
                        return;
                }

                for (const CachedTriBatch& tb : cache.batches)
                {
                    const float tdx = tb.center.x - camPos.x;
                    const float tdy = tb.center.y - camPos.y;
                    const float tdz = tb.center.z - camPos.z;
                    const float triDistSq = tdx * tdx + tdy * tdy + tdz * tdz;

                    const float reach = maxDist + tb.radius;
                    if (triDistSq > reach * reach)
                        continue;

                    if (frustum.valid)
                    {
                        if (!frustum.IntersectsSphere(tb.center, tb.radius + 2.5f))
                            continue;
                    }
                    else
                    {
                        const float triDot = tdx * camFwd.x + tdy * camFwd.y + tdz * camFwd.z;
                        if (triDot < -(tb.radius * 1.35f + 20.0f))
                            continue;
                    }

                    const float triDist = sqrtf(triDistSq);
                    const float edgeDist = std::max(1.0f, triDist - tb.radius);
                    float atten = (edgeDist > farFadePivot)
                        ? std::min(1.0f, powf(farFadePivot / edgeDist, 0.90f))
                        : 1.0f;

                    if (triDist > 155.0f)
                    {
                        const float ultraThin = std::clamp(1.0f - (triDist - 155.0f) * (0.32f / 80.0f), 0.68f, 1.0f);
                        atten *= ultraThin;
                    }

                    uint32_t keepCount = static_cast<uint32_t>(static_cast<float>(tb.count) * atten + 0.5f);
                    if (keepCount == 0 && atten > 0.05f)
                        keepCount = 1;
                    keepCount = std::min(keepCount, tb.count);
                    if (keepCount == 0)
                        continue;

                    // Unified 6-blade mesh across 0..155m (ZERO mid-range pop!),
                    // bucketed front-to-back (0..40m drawn FIRST -> 40..155m drawn SECOND with the EXACT same mesh & shader)
                    // so foreground grass writes Z first and rejects occluded background grass pixels early!
                    if (triDist < 40.0f)
                    {
                        s_nearSlices[tb.slotIdx].push_back({ cacheIdx, tb.offset, keepCount });
                        s_nearSliceTotal[tb.slotIdx] += keepCount;
                    }
                    else if (triDist < 155.0f)
                    {
                        s_midFarSlices[tb.slotIdx].push_back({ cacheIdx, tb.offset, keepCount });
                        s_midFarSliceTotal[tb.slotIdx] += keepCount;
                    }
                    else
                    {
                        s_ultraFarSlices[tb.slotIdx].push_back({ cacheIdx, tb.offset, keepCount });
                        s_ultraFarSliceTotal[tb.slotIdx] += keepCount;
                    }
                }
            };

            // Step 1: Always validate & emit active cached grass buildings (~30-70 entries) every frame
            // so frustum culling, distance fade, and rendering stay 100% frame-accurate at any FPS.
            const float cacheHorizonSq = cacheHorizon * cacheHorizon;
            const size_t nCachesBefore = s_grassCaches.size();
            for (size_t ci = 0; ci < nCachesBefore; ++ci)
            {
                BuildingGrassCache& cache = s_grassCaches[ci];
                if (!cache.active)
                    continue;

                const int slot = static_cast<int>(cache.poolSlot);
                if (slot < 0 || slot >= poolSize || buildingPool->m_byteMap[slot].bEmpty)
                {
                    FreeCacheSlot(static_cast<int32_t>(ci));
                    continue;
                }

                CBuilding* b = &buildingPool->m_pObjects[slot];
                if (b != cache.entityPtr || b->bIsBIGBuilding || b->bIsProcObject ||
                    b->bRemoveFromWorld || b->m_nAreaCode != CGame::currArea)
                {
                    FreeCacheSlot(static_cast<int32_t>(ci));
                    continue;
                }

                const int modelIdx = b->m_nModelIndex;
                CBaseModelInfo* mi = (modelIdx >= 0) ? CModelInfo::GetModelInfo(modelIdx) : nullptr;
                CColModel* curCol = mi ? mi->m_pColModel : nullptr;
                if (!curCol || !curCol->m_pColData)
                {
                    FreeCacheSlot(static_cast<int32_t>(ci));
                    continue;
                }

                const CVector bPos = b->GetPosition();
                const float dx = bPos.x - camPos.x;
                const float dy = bPos.y - camPos.y;
                const float dz = bPos.z - camPos.z;
                const float distSq = dx * dx + dy * dy + dz * dz;
                const float colReach = cacheHorizon + std::max(0.0f, curCol->m_boundSphere.m_fRadius) + curCol->m_boundSphere.m_vecCenter.Magnitude();
                if (distSq > colReach * colReach)
                    continue;

                if (cache.modelIndex != modelIdx || cache.colModel != curCol || cache.cfgSnap != curSnap)
                    cache.Reset(static_cast<uint32_t>(slot), b, curCol, curSnap);

                cache.lastSeenFrame = curFrame;
                if (!cache.complete)
                {
                    s_pendingBuilds.push_back({ slot, static_cast<int32_t>(ci), distSq, b, curCol });
                    continue;
                }

                emitCacheBatches(static_cast<int32_t>(ci), cache);
            }

            // Step 2: Incremental CBuilding pool discovery scan (1/8 of pool per frame -> full sweep every ~50ms,
            // well inside the 180m cacheHorizon buffer; immediate full scan on teleport/area/config change).
            const float camJumpDx = camPos.x - s_lastScanCamX;
            const float camJumpDy = camPos.y - s_lastScanCamY;
            const float camJumpDz = camPos.z - s_lastScanCamZ;
            const bool camTeleported = !s_hasLastScanCam ||
                (camJumpDx * camJumpDx + camJumpDy * camJumpDy + camJumpDz * camJumpDz > 20.0f * 20.0f);
            const bool needFullScan = camTeleported ||
                (s_activeCacheCount == 0) ||
                (s_lastScanArea != CGame::currArea) ||
                (!s_hasLastScanSnap || s_lastScanSnap != curSnap);

            s_lastScanCamX = camPos.x;
            s_lastScanCamY = camPos.y;
            s_lastScanCamZ = camPos.z;
            s_hasLastScanCam = true;
            s_lastScanArea = CGame::currArea;
            s_lastScanSnap = curSnap;
            s_hasLastScanSnap = true;

            int scanStart = 0;
            int scanCount = poolSize;
            if (!needFullScan && poolSize > 512)
            {
                scanCount = (poolSize + 7) / 8;
                if (s_poolScanCursor >= poolSize)
                    s_poolScanCursor = 0;
                scanStart = s_poolScanCursor;
                s_poolScanCursor += scanCount;
                if (s_poolScanCursor >= poolSize)
                    s_poolScanCursor = 0;
            }
            else
            {
                s_poolScanCursor = 0;
            }

            for (int step = 0; step < scanCount; ++step)
            {
                int i = scanStart + step;
                if (i >= poolSize)
                    i -= poolSize;

                if (s_slotToCache[i] >= 0 || buildingPool->m_byteMap[i].bEmpty)
                    continue;

                CBuilding* b = &buildingPool->m_pObjects[i];
                if (b->bIsBIGBuilding || b->bIsProcObject || b->bRemoveFromWorld || b->m_nAreaCode != CGame::currArea)
                    continue;

                const int modelIdx = b->m_nModelIndex;
                if (modelIdx < 0)
                    continue;

                CBaseModelInfo* mi = CModelInfo::GetModelInfo(modelIdx);
                CColModel* curCol = mi ? mi->m_pColModel : nullptr;
                if (!curCol || !curCol->m_pColData)
                    continue;

                // Instant O(1) skip for known non-grass models (buildings, poles, walls, fences)
                if (modelIdx < kMaxCachedModelId && s_modelColPtr[modelIdx] == curCol && s_modelHasGrass[modelIdx] < 0)
                    continue;

                // Include colModel bounding radius + center offset so edge-of-chunk hillside terrain never pops out!
                const CVector bPos = b->GetPosition();
                const float dx = bPos.x - camPos.x;
                const float dy = bPos.y - camPos.y;
                const float dz = bPos.z - camPos.z;
                const float distSq = dx * dx + dy * dy + dz * dz;
                const float colReach = cacheHorizon + std::max(0.0f, curCol->m_boundSphere.m_fRadius) + curCol->m_boundSphere.m_vecCenter.Magnitude();
                if (distSq > colReach * colReach)
                    continue;

                CCollisionData* colData = curCol->m_pColData;
                if (!colData || colData->m_nNumTriangles <= 0 || !colData->m_pTriangles || !colData->m_pVertices)
                    continue;

                if (modelIdx >= kMaxCachedModelId || s_modelColPtr[modelIdx] != curCol || s_modelHasGrass[modelIdx] == 0)
                {
                    bool anyGrass = false;
                    const int nT = static_cast<int>(colData->m_nNumTriangles);
                    for (int t = 0; t < nT; ++t)
                    {
                        if (s_matPlantPropLut[colData->m_pTriangles[t].m_nMaterial])
                        {
                            anyGrass = true;
                            break;
                        }
                    }
                    if (modelIdx < kMaxCachedModelId)
                    {
                        s_modelColPtr[modelIdx] = curCol;
                        s_modelHasGrass[modelIdx] = anyGrass ? 1 : -1;
                    }
                    if (!anyGrass)
                        continue;
                }

                s_pendingBuilds.push_back({ i, -1, distSq, b, curCol });
            }
            (void)cacheHorizonSq;

            // Dedicated post-collection build timer & nearest-first priority queue so highway hills never starve behind pool scan time
            int trisBuilt = 0;
            if (!s_pendingBuilds.empty())
            {
                if (s_pendingBuilds.size() > 1)
                {
                    std::sort(s_pendingBuilds.begin(), s_pendingBuilds.end(), [](const PendingBuildItem& a, const PendingBuildItem& b)
                    {
                        return a.distSq < b.distSq;
                    });
                }

                LARGE_INTEGER tBuildStart = {};
                QueryPerformanceCounter(&tBuildStart);
                const bool hasUrgentNear = (s_pendingBuilds[0].distSq < 220.0f * 220.0f);
                const double buildBudgetMs = hasUrgentNear ? 1.25 : 0.50;
                const LONGLONG deadlineQpc = tBuildStart.QuadPart + static_cast<LONGLONG>(buildBudgetMs * static_cast<double>(s_freq.QuadPart) / 1000.0);
                bool budgetExhausted = false;

                for (PendingBuildItem& item : s_pendingBuilds)
                {
                    if (!budgetExhausted)
                    {
                        LARGE_INTEGER tNow = {};
                        QueryPerformanceCounter(&tNow);
                        if (tNow.QuadPart >= deadlineQpc)
                        {
                            budgetExhausted = true;
                        }
                        else
                        {
                            if (item.cacheIdx < 0)
                                item.cacheIdx = AllocCacheSlot(static_cast<uint32_t>(item.poolIdx), item.b, item.col, curSnap);

                            if (!BuildBuildingGrassCacheStep(item.b, s_grassCaches[item.cacheIdx], curSnap, deadlineQpc, trisBuilt))
                                budgetExhausted = true;
                        }
                    }

                    if (item.cacheIdx >= 0)
                    {
                        BuildingGrassCache& cache = s_grassCaches[item.cacheIdx];
                        cache.lastSeenFrame = curFrame;
                        if (!cache.batches.empty())
                            emitCacheBatches(item.cacheIdx, cache);
                    }
                }
            }

            // Amortized incremental cache prune (max 24 slots checked per frame: zero GC spikes)
            if (!s_grassCaches.empty())
            {
                const size_t nCaches = s_grassCaches.size();
                const size_t checks = std::min<size_t>(24, nCaches);
                for (size_t c = 0; c < checks; ++c)
                {
                    if (s_pruneCursor >= nCaches)
                        s_pruneCursor = 0;
                    BuildingGrassCache& entry = s_grassCaches[s_pruneCursor];
                    if (entry.active && (curFrame - entry.lastSeenFrame > 360u))
                        FreeCacheSlot(static_cast<int32_t>(s_pruneCursor));
                    ++s_pruneCursor;
                }
            }

            LARGE_INTEGER tEnd = {};
            QueryPerformanceCounter(&tEnd);
            s_lastCollectMs = static_cast<double>(tEnd.QuadPart - tStart.QuadPart) * invFreqMs;
            s_lastBuiltTris = trisBuilt;
        }
        __except(EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    // =========================================================================
    // Player / Vehicle Trample Trails
    // =========================================================================
    void UpdateTrampleTrail(float timeSec, float outTramplePts[8 * 4])
    {
        memset(outTramplePts, 0, 8 * 4 * sizeof(float));
        if (!Config::GetTrample())
            return;

        CPed* player = FindPlayerPed();
        if (!player)
            return;

        CVector pos = player->GetPosition();
        float radius = Config::GetInteractRadius();
        CVehicle* veh = FindPlayerVehicle(-1, false);
        if (veh)
        {
            pos = veh->GetPosition();
            radius *= 1.45f;
        }

        s_trampleTrail[0].pos = pos;
        s_trampleTrail[0].baseRadius = radius;
        s_trampleTrail[0].spawnTimeSec = timeSec;
        s_trampleTrail[0].active = true;

        const float dx = pos.x - s_lastTrampleRecordPos.x;
        const float dy = pos.y - s_lastTrampleRecordPos.y;
        const float dz = pos.z - s_lastTrampleRecordPos.z;
        if (dx * dx + dy * dy + dz * dz >= 1.2f)
        {
            s_trampleTrail[s_trampleWriteIdx].pos = pos;
            s_trampleTrail[s_trampleWriteIdx].baseRadius = radius * 0.92f;
            s_trampleTrail[s_trampleWriteIdx].spawnTimeSec = timeSec;
            s_trampleTrail[s_trampleWriteIdx].active = true;

            s_trampleWriteIdx = 1 + (s_trampleWriteIdx % 7);
            s_lastTrampleRecordPos = pos;
        }

        const float maxAge = std::max(5.0f, Config::GetTrampleTime());
        for (int k = 0; k < 8; ++k)
        {
            if (!s_trampleTrail[k].active)
                continue;

            float age = timeSec - s_trampleTrail[k].spawnTimeSec;
            if (age < 0.0f || age > maxAge)
            {
                if (k > 0) s_trampleTrail[k].active = false;
                continue;
            }

            float decay = 1.0f - (age / maxAge);
            outTramplePts[k * 4 + 0] = s_trampleTrail[k].pos.x;
            outTramplePts[k * 4 + 1] = s_trampleTrail[k].pos.y;
            outTramplePts[k * 4 + 2] = s_trampleTrail[k].pos.z;
            outTramplePts[k * 4 + 3] = s_trampleTrail[k].baseRadius * decay;
        }
    }

    // =========================================================================
    // D3D9 Rendering Pipeline
    // =========================================================================
    void RenderGrassBatches(IDirect3DDevice9* device)
    {
        if (!EnsureD3DResources(device))
            return;

        UINT totalNear = 0, totalMidFar = 0, totalUltraFar = 0;
        for (int s = 0; s < 16; ++s)
        {
            totalNear += s_nearSliceTotal[s];
            totalMidFar += s_midFarSliceTotal[s];
            totalUltraFar += s_ultraFarSliceTotal[s];
        }
        const UINT totalInstances = totalNear + totalMidFar + totalUltraFar;

        s_lastRenderedTufts = static_cast<int>(totalInstances);
        s_lastActiveBatches = 0;

        if (totalInstances == 0)
            return;

        HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if ((hGameWnd && IsIconic(hGameWnd)) || device->TestCooperativeLevel() != D3D_OK)
            return;

        if (!EnsureInstanceVB(device, totalInstances))
            return;

        UINT nearOffset[16] = { 0 };
        UINT nearCount[16] = { 0 };
        UINT midFarOffset[16] = { 0 };
        UINT midFarCount[16] = { 0 };
        UINT ultraFarOffset[16] = { 0 };
        UINT ultraFarCount[16] = { 0 };

        LARGE_INTEGER tRenderStart = {}, tAfterUpload = {};
        QueryPerformanceCounter(&tRenderStart);

        GrassInstance* lockedInst = nullptr;
        UINT baseInst = 0;
        if (s_instanceVBCursor + totalInstances <= s_instanceVBCapacity)
        {
            baseInst = s_instanceVBCursor;
            if (FAILED(s_pInstanceVB->Lock(
                baseInst * sizeof(GrassInstance),
                totalInstances * sizeof(GrassInstance),
                reinterpret_cast<void**>(&lockedInst),
                D3DLOCK_NOOVERWRITE)) || !lockedInst)
                return;
        }
        else
        {
            s_instanceVBCursor = 0;
            baseInst = 0;
            if (FAILED(s_pInstanceVB->Lock(
                0,
                0,
                reinterpret_cast<void**>(&lockedInst),
                D3DLOCK_DISCARD)) || !lockedInst)
                return;
        }
        s_instanceVBCursor = baseInst + totalInstances;

        UINT cursor = 0;
        auto appendTier = [&](std::vector<GrassSlice>* slices, const uint32_t* totals, UINT* outOffset, UINT* outCount)
        {
            for (int s = 0; s < 16; ++s)
            {
                outOffset[s] = cursor;
                outCount[s] = totals[s];
                for (const GrassSlice& sl : slices[s])
                {
                    const std::vector<GrassInstance>& instVec = s_grassCaches[sl.cacheIdx].instances;
                    memcpy(&lockedInst[cursor], &instVec[sl.offset], sl.count * sizeof(GrassInstance));
                    cursor += sl.count;
                }
            }
        };
        if (totalNear > 0)
            appendTier(s_nearSlices, s_nearSliceTotal, nearOffset, nearCount);
        if (totalMidFar > 0)
            appendTier(s_midFarSlices, s_midFarSliceTotal, midFarOffset, midFarCount);
        if (totalUltraFar > 0)
            appendTier(s_ultraFarSlices, s_ultraFarSliceTotal, ultraFarOffset, ultraFarCount);
        s_pInstanceVB->Unlock();
        QueryPerformanceCounter(&tAfterUpload);

        // Per-frame immutable D3D9 stateblock (never calls Capture() on a reused block across frames,
        // avoiding nvd3dum.dll Threaded Optimization races with stream/shader/texture state)
        IDirect3DStateBlock9* pFrameSB = nullptr;
        if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &pFrameSB)) || !pFrameSB)
            return;
        BindRwTextureStage0(nullptr); // Reset RW stage-0 cache so first batch always binds cleanly

        // RenderWare View & Projection Matrices
        const D3DXMATRIX& matView = *reinterpret_cast<const D3DXMATRIX*>(0x00C9BC80);
        const D3DXMATRIX& matProj = *reinterpret_cast<const D3DXMATRIX*>(0x008E2458);
        D3DXMATRIX matVP;
        D3DXMatrixMultiply(&matVP, &matView, &matProj);

        const CVector camPos = TheCamera.GetPosition();

        // High-precision QPC timer for microsecond-smooth wind physics at any framerate
        static LARGE_INTEGER s_qpcFreq = {};
        static LARGE_INTEGER s_qpcStart = {};
        if (s_qpcFreq.QuadPart == 0)
        {
            QueryPerformanceFrequency(&s_qpcFreq);
            QueryPerformanceCounter(&s_qpcStart);
        }
        LARGE_INTEGER qpcNow = {};
        QueryPerformanceCounter(&qpcNow);
        const double qpcSec = (s_qpcFreq.QuadPart > 0)
            ? (static_cast<double>(qpcNow.QuadPart - s_qpcStart.QuadPart) / static_cast<double>(s_qpcFreq.QuadPart))
            : (static_cast<double>(CTimer::m_snTimeInMilliseconds) * 0.001);

        const bool gamePaused = (*reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0);
        float dtWind = 0.0f;
        if (s_prevWindQpcSec >= 0.0 && !gamePaused)
            dtWind = static_cast<float>(std::clamp(qpcSec - s_prevWindQpcSec, 0.0, 0.1));
        s_prevWindQpcSec = qpcSec;
        const float timeSec = static_cast<float>(qpcSec);

        // TimeCycle lighting & sun direction (CColourSet floats at 0x00B7C4A0)
        const int tcIdx = *reinterpret_cast<int*>(0x00B79FD0);
        const CVector* sunDirs = reinterpret_cast<const CVector*>(0x00B7CA50);
        CVector sunDir = (tcIdx >= 0 && tcIdx < 16) ? sunDirs[tcIdx] : CVector(0.3f, 0.3f, 0.9f);
        float sunLen = sqrtf(sunDir.x * sunDir.x + sunDir.y * sunDir.y + sunDir.z * sunDir.z);
        if (sunLen > 0.001f)
        {
            sunDir.x /= sunLen;
            sunDir.y /= sunLen;
            sunDir.z /= sunLen;
        }
        else
        {
            sunDir = CVector(0.3f, 0.3f, 0.9f);
        }

        const float ambBriScale = std::clamp(*reinterpret_cast<const float*>(0x008CD060), 0.1f, 3.0f);
        const float tcAmbR = std::clamp(*reinterpret_cast<const float*>(0x00B7C4A0) * ambBriScale, 0.0f, 1.5f);
        const float tcAmbG = std::clamp(*reinterpret_cast<const float*>(0x00B7C4A4) * ambBriScale, 0.0f, 1.5f);
        const float tcAmbB = std::clamp(*reinterpret_cast<const float*>(0x00B7C4A8) * ambBriScale, 0.0f, 1.5f);

        const float tcDirR = std::clamp(*reinterpret_cast<const float*>(0x00B7C4B8), 0.0f, 1.5f);
        const float tcDirG = std::clamp(*reinterpret_cast<const float*>(0x00B7C4BC), 0.0f, 1.5f);
        const float tcDirB = std::clamp(*reinterpret_cast<const float*>(0x00B7C4C0), 0.0f, 1.5f);

        const float skyTopR = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4C4)) * (1.0f / 255.0f);
        const float skyTopG = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4C6)) * (1.0f / 255.0f);
        const float skyTopB = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4C8)) * (1.0f / 255.0f);
        const float skyBotR = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4CA)) * (1.0f / 255.0f);
        const float skyBotG = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4CC)) * (1.0f / 255.0f);
        const float skyBotB = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4CE)) * (1.0f / 255.0f);

        const float sunCoreR = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4D0)) * (1.0f / 255.0f);
        const float sunCoreG = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4D2)) * (1.0f / 255.0f);
        const float sunCoreB = static_cast<float>(*reinterpret_cast<const uint16_t*>(0x00B7C4D4)) * (1.0f / 255.0f);

        // Compute day/night & dusk attenuation using real solar elevation and GTA's dayNightBalance so sunset (e.g. 19:00) settles calmly with terrain
        const float dayNightBalance = std::clamp(*reinterpret_cast<const float*>(0x008D12C0), 0.0f, 1.0f);
        const float cloudMax = std::clamp(std::max({
            *reinterpret_cast<const float*>(0x00C81304), // CWeather::CloudCoverage
            *reinterpret_cast<const float*>(0x00C81324), // CWeather::Foggyness
            *reinterpret_cast<const float*>(0x00C81300)  // CWeather::Rain
        }), 0.0f, 1.0f);
        const float skyLum = std::clamp((skyTopR + skyTopG + skyTopB + skyBotR + skyBotG + skyBotB) * (1.0f / 6.0f), 0.0f, 1.0f);
        const float twilightGate = std::clamp((sunDir.z + 0.22f) * 4.0f, 0.0f, 1.0f);
        const float warmSunset = std::clamp((skyBotR - skyBotB) * 1.45f + (skyTopR - skyTopB) * 0.90f, 0.0f, 1.0f) * twilightGate;

        const float directSunElev = std::clamp((sunDir.z + 0.12f) * 2.50f, 0.0f, 1.0f);
        const float directSunVis = std::clamp(directSunElev * (1.0f - cloudMax * 0.58f) * (1.0f - dayNightBalance * 0.65f), 0.0f, 1.0f);
        const float skyDay = std::min(1.0f, skyLum * 1.75f) * (1.0f - dayNightBalance * 0.48f);
        const float dayStrength = std::clamp(std::max(directSunElev * 0.85f + 0.15f * twilightGate, skyDay), 0.0f, 1.0f);
        const float sceneLevel = 0.36f + 0.64f * dayStrength;

        const float brightness = Config::GetBrightness();

        // Sky hemisphere fill neutralized toward gray-cool so blue sky never forces cyan and red timecyc Amb never starves blue
        const float skyFillRawR = std::clamp(skyBotR + (skyTopR - skyBotR) * 0.45f, 0.0f, 1.0f);
        const float skyFillRawG = std::clamp(skyBotG + (skyTopG - skyBotG) * 0.45f, 0.0f, 1.0f);
        const float skyFillRawB = std::clamp(skyBotB + (skyTopB - skyBotB) * 0.45f, 0.0f, 1.0f);
        const float skyFillAvg = (skyFillRawR + skyFillRawG + skyFillRawB) * 0.333333f;
        const float skyFillR = skyFillRawR + (skyFillAvg - skyFillRawR) * 0.55f;
        const float skyFillG = skyFillRawG + (skyFillAvg - skyFillRawG) * 0.55f;
        const float skyFillB = skyFillRawB + (skyFillAvg - skyFillRawB) * 0.50f;
        const float skyAmbScale = 0.13f + 0.05f * dayStrength;
        const float tcAmbNeutral = (tcAmbR + tcAmbG + tcAmbB) * 0.333333f;
        const float balAmbR = tcAmbR * 0.55f + tcAmbNeutral * 0.45f;
        const float balAmbG = tcAmbG * 0.55f + tcAmbNeutral * 0.45f;
        const float balAmbB = tcAmbB * 0.55f + tcAmbNeutral * 0.45f;

        // Moonlight/twilight blue-slate floor prevents dark/red custom timecyc Amb values from starving grass blue or turning black
        const float duskFloor = (0.040f + 0.028f * dayStrength) * (1.0f - dayNightBalance * 0.35f);
        float ambVec[3] = {
            std::clamp(balAmbR * 0.52f + skyFillR * skyAmbScale + duskFloor * 0.90f, 0.085f, 0.24f),
            std::clamp(balAmbG * 0.52f + skyFillG * skyAmbScale + duskFloor * 0.95f, 0.095f, 0.25f),
            std::clamp(balAmbB * 0.52f + skyFillB * skyAmbScale + duskFloor * 1.12f, 0.120f, 0.26f)
        };

        // Standard GTA SA TimeCycle directional & sunset warmth weighting
        const float lowSunWarm = std::clamp(1.0f - directSunVis * 1.15f, 0.0f, 1.0f) * twilightGate;

        const float baseDirR = (0.15f + 0.13f * dayStrength) + warmSunset * 0.06f;
        const float baseDirG = (0.17f + 0.12f * dayStrength) + warmSunset * 0.02f;
        const float baseDirB = (0.23f + 0.10f * dayStrength) - warmSunset * 0.02f;

        const float sunBeamR = (0.36f + tcDirR * 0.06f + lowSunWarm * 0.08f) * directSunVis;
        const float sunBeamG = (0.34f + tcDirG * 0.06f) * directSunVis;
        const float sunBeamB = (0.29f + tcDirB * 0.05f - lowSunWarm * 0.06f) * directSunVis;

        float dirVec[3] = {
            std::clamp(baseDirR + sunBeamR, 0.15f, 0.68f),
            std::clamp(baseDirG + sunBeamG, 0.17f, 0.64f),
            std::clamp(baseDirB + sunBeamB, 0.20f, 0.58f)
        };

        // Optional live Warm Olive color tone (ColorTone == 1) vs default Fresh Green (ColorTone == 0)
        if (Config::GetColorTone() == 1)
        {
            dirVec[0] *= 1.18f;
            dirVec[1] *= 0.94f;
            dirVec[2] *= 1.06f;
            ambVec[0] *= 1.14f;
            ambVec[1] *= 0.95f;
            ambVec[2] *= 1.04f;
        }

        // Wind animation parameters driven by GTA SA CWeather
        float windAmp = 0.0f;
        float windDirX = 0.70710677f;
        float windDirY = 0.70710677f;
        const float windFreq = 0.15f;
        const float windMaxDist = 160.0f;
        if (Config::GetWind())
        {
            float rawWind = std::max(CWeather::Wind, 0.0f);
            windAmp = (rawWind * 2.5f + 1.0f) * 0.10f * std::clamp(Config::GetWindStrength(), 0.0f, 8.0f);
            float wx = CWeather::WindDir.x;
            float wy = CWeather::WindDir.y;
            float wLen = sqrtf(wx * wx + wy * wy);
            if (wLen > 0.001f)
            {
                windDirX = wx / wLen;
                windDirY = wy / wLen;
            }
            if (dtWind > 0.0f)
            {
                const double advance = static_cast<double>(dtWind) * (0.65 + static_cast<double>(rawWind) * 0.45);
                s_windScrollX += static_cast<double>(windDirX) * advance;
                s_windScrollY += static_cast<double>(windDirY) * advance;
                if (s_windScrollX > 16384.0) s_windScrollX -= 32768.0;
                else if (s_windScrollX < -16384.0) s_windScrollX += 32768.0;
                if (s_windScrollY > 16384.0) s_windScrollY -= 32768.0;
                else if (s_windScrollY < -16384.0) s_windScrollY += 32768.0;
            }
        }

        const float nearMaxDist = 60.0f;
        const float farMaxDist = Config::GetFarGrass() ? std::max(85.0f, Config::GetFarDistance()) : nearMaxDist;
        const float fadeEnd = farMaxDist;
        const float fadeStart = fadeEnd * 0.72f;
        const float invFadeRange = (fadeEnd > fadeStart + 0.001f) ? (1.0f / (fadeEnd - fadeStart)) : 1.0f;

        // Build VS constants c0..c27
        float vsConsts[28 * 4] = { 0.0f };

        // c0..c3: uViewProj (column-major in HLSL)
        D3DXMATRIX matVPT;
        D3DXMatrixTranspose(&matVPT, &matVP);
        memcpy(&vsConsts[0 * 4], &matVPT, 16 * sizeof(float));

        // c4..c7: uView
        D3DXMATRIX matViewT;
        D3DXMatrixTranspose(&matViewT, &matView);
        memcpy(&vsConsts[4 * 4], &matViewT, 16 * sizeof(float));

        // c8: uCamPosAndTime
        vsConsts[8 * 4 + 0] = camPos.x;
        vsConsts[8 * 4 + 1] = camPos.y;
        vsConsts[8 * 4 + 2] = camPos.z;
        vsConsts[8 * 4 + 3] = timeSec;

        // c9: uWindParams
        vsConsts[9 * 4 + 0] = windDirX;
        vsConsts[9 * 4 + 1] = windDirY;
        vsConsts[9 * 4 + 2] = windAmp;
        vsConsts[9 * 4 + 3] = Config::GetFanOut();

        // c10: uFadeParams
        vsConsts[10 * 4 + 0] = fadeStart;
        vsConsts[10 * 4 + 1] = invFadeRange;
        vsConsts[10 * 4 + 2] = Config::GetDensity();
        vsConsts[10 * 4 + 3] = fadeEnd;

        // c11: uInteractParams (moderate daytime backlight prevents light-green glare when facing 18:00/noon sun)
        vsConsts[11 * 4 + 0] = Config::GetInteractStrength();
        vsConsts[11 * 4 + 1] = Config::GetAO() ? Config::GetAOStrength() : 0.0f;
        vsConsts[11 * 4 + 2] = Config::GetColourVariation();
        vsConsts[11 * 4 + 3] = Config::GetBacklight() * (0.10f + 0.30f * directSunVis + 0.14f * warmSunset * twilightGate);

        // c12: uLightParams
        const float baseOpacity = Config::GetOpacity();
        vsConsts[12 * 4 + 0] = baseOpacity;
        vsConsts[12 * 4 + 1] = Config::GetVolume();
        vsConsts[12 * 4 + 2] = brightness;
        vsConsts[12 * 4 + 3] = Config::GetClumps();

        // c13: uSunDir
        vsConsts[13 * 4 + 0] = sunDir.x;
        vsConsts[13 * 4 + 1] = sunDir.y;
        vsConsts[13 * 4 + 2] = sunDir.z;
        vsConsts[13 * 4 + 3] = Config::GetHeightVariation();

        // c14: uAmbientCol
        vsConsts[14 * 4 + 0] = ambVec[0];
        vsConsts[14 * 4 + 1] = ambVec[1];
        vsConsts[14 * 4 + 2] = ambVec[2];
        vsConsts[14 * 4 + 3] = 1.0f;

        // c15: uDirCol
        vsConsts[15 * 4 + 0] = dirVec[0];
        vsConsts[15 * 4 + 1] = dirVec[1];
        vsConsts[15 * 4 + 2] = dirVec[2];
        vsConsts[15 * 4 + 3] = 1.0f;

        // c16..c23: uTramplePts[8]
        UpdateTrampleTrail(timeSec, &vsConsts[16 * 4]);

        // c24: uSunCol (TimeCycle sun core backlight tint + live dayNightBalance)
        const float sunBackVis = std::max(directSunVis, warmSunset * 0.22f);
        vsConsts[24 * 4 + 0] = std::clamp(0.65f * sunCoreR + 0.35f, 0.25f, 1.0f) * sunBackVis;
        vsConsts[24 * 4 + 1] = std::clamp(0.65f * sunCoreG + 0.30f, 0.25f, 1.0f) * sunBackVis;
        vsConsts[24 * 4 + 2] = std::clamp(0.65f * sunCoreB + 0.25f, 0.30f, 1.0f) * sunBackVis;
        vsConsts[24 * 4 + 3] = dayNightBalance;

        // c25: uSkyAndTime (sky hemisphere fill color & smooth QPC time)
        const float skyAtten = sceneLevel * (1.0f - cloudMax * 0.25f) * 0.75f;
        vsConsts[25 * 4 + 0] = skyFillR * skyAtten;
        vsConsts[25 * 4 + 1] = skyFillG * skyAtten;
        vsConsts[25 * 4 + 2] = skyFillB * skyAtten;
        vsConsts[25 * 4 + 3] = timeSec;

        // c26: uWindField (integrated scrolling 2D wave offsets & gust scale)
        vsConsts[26 * 4 + 0] = static_cast<float>(s_windScrollX);
        vsConsts[26 * 4 + 1] = static_cast<float>(s_windScrollY);
        vsConsts[26 * 4 + 2] = windFreq;
        vsConsts[26 * 4 + 3] = windMaxDist;

        // Gather scene fog parameters (evaluated per-vertex in VS c27 so PS stays branchless)
        DWORD fogEnabled = 0, fogColor = 0, fogStartBits = 0, fogEndBits = 0;
        DWORD fogTableMode = 0, fogVertexMode = 0, fogDensityBits = 0;
        device->GetRenderState(D3DRS_FOGENABLE, &fogEnabled);
        device->GetRenderState(D3DRS_FOGCOLOR, &fogColor);
        device->GetRenderState(D3DRS_FOGSTART, &fogStartBits);
        device->GetRenderState(D3DRS_FOGEND, &fogEndBits);
        device->GetRenderState(D3DRS_FOGTABLEMODE, &fogTableMode);
        device->GetRenderState(D3DRS_FOGVERTEXMODE, &fogVertexMode);
        device->GetRenderState(D3DRS_FOGDENSITY, &fogDensityBits);

        float fogStart = *reinterpret_cast<float*>(&fogStartBits);
        float fogEnd = *reinterpret_cast<float*>(&fogEndBits);
        const float fogDensity = std::clamp(*reinterpret_cast<float*>(&fogDensityBits), 0.0f, 1.0f);
        if (fogEnd <= fogStart + 1.0f)
        {
            fogStart = *reinterpret_cast<float*>(0x00B7C4F4); // CColourSet::m_fFogStart
            fogEnd = *reinterpret_cast<float*>(0x00B7C4F0);   // CColourSet::m_fFarClip
        }

        const DWORD rawFogMode = (fogTableMode != D3DFOG_NONE) ? fogTableMode : fogVertexMode;
        float shaderFogMode = 0.0f;
        if (fogEnabled != 0)
        {
            if (rawFogMode == D3DFOG_EXP && fogDensity > 0.00001f)
                shaderFogMode = 2.0f;
            else if (rawFogMode == D3DFOG_EXP2 && fogDensity > 0.00001f)
                shaderFogMode = 3.0f;
            else if (fogEnd > fogStart + 0.01f)
                shaderFogMode = 1.0f;
        }
        else if (fogEnd > fogStart + 1.0f)
        {
            shaderFogMode = 1.0f;
        }

        // Keep grass fog subtle & desaturated so GTA SA's saturated blue D3DRS_FOGCOLOR
        // never turns distant hills cyan/turquoise when Proper Shaders renders neutral atmospheric haze!
        const float safeFogStart = std::max(fogStart, farMaxDist * 0.65f);
        const float safeFogEnd = std::max(fogEnd, safeFogStart + farMaxDist * 0.85f);

        // c27: uVsFogParams (linear gentle haze matching Proper Shaders terrain hills)
        vsConsts[27 * 4 + 0] = safeFogStart;
        vsConsts[27 * 4 + 1] = 1.0f / std::max(safeFogEnd - safeFogStart, 1.0f);
        vsConsts[27 * 4 + 2] = std::min(fogDensity, 0.0025f);
        vsConsts[27 * 4 + 3] = (shaderFogMode > 0.5f) ? 1.0f : 0.0f;

        device->SetVertexShaderConstantF(0, vsConsts, 28);

        float fogR = static_cast<float>((fogColor >> 16) & 0xFF) * (1.0f / 255.0f);
        float fogG = static_cast<float>((fogColor >> 8) & 0xFF) * (1.0f / 255.0f);
        float fogB = static_cast<float>(fogColor & 0xFF) * (1.0f / 255.0f);
        if (fogR + fogG + fogB < 0.001f && dayStrength > 0.05f)
        {
            fogR = skyBotR;
            fogG = skyBotG;
            fogB = skyBotB;
        }
        // Desaturate fog color 70% toward neutral luminance so distant hill grass never tints cyan
        const float fogLuma = fogR * 0.299f + fogG * 0.587f + fogB * 0.114f;
        fogR = fogR * 0.30f + fogLuma * 0.70f;
        fogG = fogG * 0.30f + fogLuma * 0.70f;
        fogB = fogB * 0.30f + fogLuma * 0.70f;

        const float wetSpec = std::max(CWeather::WetRoads, CWeather::Rain) * 0.25f;
        float psConsts[2 * 4] = { 0.0f };
        // c0: uPsTint
        psConsts[0] = baseOpacity;
        psConsts[1] = wetSpec;
        psConsts[2] = 0.0f;
        psConsts[3] = 0.0f;
        // c1: uFogColor
        psConsts[4] = fogR;
        psConsts[5] = fogG;
        psConsts[6] = fogB;
        psConsts[7] = 1.0f;

        device->SetPixelShaderConstantF(0, psConsts, 2);

        device->SetVertexDeclaration(s_pVertexDecl);

        if (s_maxAnisotropy == 0)
        {
            D3DCAPS9 caps = {};
            s_maxAnisotropy = SUCCEEDED(device->GetDeviceCaps(&caps))
                ? std::clamp(caps.MaxAnisotropy, 1ul, 8ul)
                : 1ul;
        }

        const float nearMipBias = -0.35f;
        const DWORD nearMipBiasBits = *reinterpret_cast<const DWORD*>(&nearMipBias);
        const float farMipBias = 0.0f;
        const DWORD farMipBiasBits = *reinterpret_cast<const DWORD*>(&farMipBias);
        const DWORD nearMinFilter = (s_maxAnisotropy > 1) ? D3DTEXF_ANISOTROPIC : D3DTEXF_LINEAR;

        // Explicitly reset render states touched by external shader mods so blades never inherit gamma/stencil/depth bias flicker
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
        device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, 0);
        device->SetRenderState(D3DRS_DEPTHBIAS, 0);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);

        int lastBoundSlot = -1;
        int lastSamplerMode = -1; // 1 = crisp near (Aniso -1 bias), 0 = fast far (Aniso 2x -0.5 bias)
        float lastOpacityMul = 1.0f;
        auto bindAndDrawMesh = [&](int s, const GrassMeshSlot& mesh, UINT offset, UINT count, bool crispNearMip, bool countBatches)
        {
            const int desiredMode = crispNearMip ? 1 : 0;
            if (s != lastBoundSlot || desiredMode != lastSamplerMode)
            {
                RwTexture* rwTex = GetSlotRwTexture(s);
                if (!rwTex)
                    return;
                BindRwTextureStage0(rwTex); // Always apply sampler states after RwD3D9SetTexture (0x007FDE70) which overwrites filter/addressing
                device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
                device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
                device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
                device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
                if (crispNearMip)
                {
                    device->SetSamplerState(0, D3DSAMP_MINFILTER, nearMinFilter);
                    device->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, (std::min)(s_maxAnisotropy, 4ul));
                    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, nearMipBiasBits);
                }
                else
                {
                    // 2x Anisotropic sampling with -0.5 mip bias keeps vertical grass stems crisp and bright without sub-pixel blur
                    device->SetSamplerState(0, D3DSAMP_MINFILTER, nearMinFilter);
                    device->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, (std::min)(s_maxAnisotropy, 2ul));
                    device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, farMipBiasBits);
                }
                lastSamplerMode = desiredMode;
                lastBoundSlot = s;
            }

            if (fabsf(mesh.opacityMul - lastOpacityMul) > 0.0001f)
            {
                float c0[4] = { baseOpacity * mesh.opacityMul, wetSpec, 0.0f, 0.0f };
                device->SetPixelShaderConstantF(0, c0, 1);
                lastOpacityMul = mesh.opacityMul;
            }

            device->SetStreamSource(0, mesh.vb, 0, sizeof(GrassVertex));
            device->SetStreamSource(1, s_pInstanceVB, (baseInst + offset) * sizeof(GrassInstance), sizeof(GrassInstance));
            device->SetIndices(mesh.ib);
            device->SetStreamSourceFreq(0, D3DSTREAMSOURCE_INDEXEDDATA | count);
            device->SetStreamSourceFreq(1, D3DSTREAMSOURCE_INSTANCEDATA | 1u);

            device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, mesh.numVertices, 0, mesh.numPrimitives);
            if (countBatches)
                ++s_lastActiveBatches;
        };

        // Single-wound meshes across all LOD tiers use D3DCULL_NONE (halves vertex & primitive assembly work)
        const DWORD nearCullMode = D3DCULL_NONE;

        // Pass 1: Unified 6-blade mesh across 0..155m drawn Front-to-Back (0..40m first -> 40..155m second)
        // Both buckets use the EXACT same s_highLodMeshes & wind shader (zero visual seam!) while maximizing Z-rejection
        if (totalNear > 0 || totalMidFar > 0)
        {
            device->SetVertexShader(s_pVS);
            device->SetPixelShader(s_pPS);
            device->SetRenderState(D3DRS_CULLMODE, nearCullMode);
            if (totalNear > 0)
            {
                for (int s = 0; s < 16; ++s)
                {
                    if (nearCount[s] > 0 && s_highLodMeshes[s].valid)
                        bindAndDrawMesh(s, s_highLodMeshes[s], nearOffset[s], nearCount[s], true, true);
                }
            }
            if (totalMidFar > 0)
            {
                for (int s = 0; s < 16; ++s)
                {
                    if (midFarCount[s] > 0 && s_highLodMeshes[s].valid)
                        bindAndDrawMesh(s, s_highLodMeshes[s], midFarOffset[s], midFarCount[s], false, true);
                }
            }
        }

        // Pass 2: Ultra-Far 155m+ drawn with lightweight Far shaders & 3-blade single-wound meshes
        if (totalUltraFar > 0)
        {
            device->SetVertexShader(s_pFarVS);
            device->SetPixelShader(s_pFarPS);
            device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);

            for (int s = 0; s < 16; ++s)
            {
                if (ultraFarCount[s] > 0 && s_ultraFarMeshes[s].valid)
                    bindAndDrawMesh(s, s_ultraFarMeshes[s], ultraFarOffset[s], ultraFarCount[s], false, true);
            }
        }

        // Reset hardware stream instancing
        device->SetStreamSourceFreq(0, 1);
        device->SetStreamSourceFreq(1, 1);
        device->SetStreamSource(1, nullptr, 0, 0);

        // Clear programmable shaders & vertex declaration
        device->SetVertexShader(nullptr);
        device->SetPixelShader(nullptr);
        device->SetVertexDeclaration(nullptr);

        // Invalidate RW's stage-0 texture cache before D3D9 stateblock restores previous stage-0 texture
        BindRwTextureStage0(nullptr);

        // Restore entire D3D9 device state cleanly from per-frame stateblock
        pFrameSB->Apply();
        pFrameSB->Release();

        // Invalidate RenderWare internal FVF, shader, and state cache (MODURI.RO standard)
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));

        // Periodic log output (first 10 frames and every 300 frames thereafter)
        LARGE_INTEGER tRenderEnd = {};
        QueryPerformanceCounter(&tRenderEnd);
        const double invQpcMs = (s_qpcFreq.QuadPart > 0) ? (1000.0 / static_cast<double>(s_qpcFreq.QuadPart)) : 0.0;
        const double uploadMs = static_cast<double>(tAfterUpload.QuadPart - tRenderStart.QuadPart) * invQpcMs;
        const double submitMs = static_cast<double>(tRenderEnd.QuadPart - tAfterUpload.QuadPart) * invQpcMs;

        static uint32_t s_frameCounter = 0;
        ++s_frameCounter;
        if (s_frameCounter <= 10 || s_frameCounter % 300 == 1)
        {
            LogInfo("[Frame %u] Grass Stats: Cam(%.1f, %.1f, %.1f) | Front: %u, Mid: %u, UltraFar: %u | Total: %u | Cache: %zu | Batches: %d | Collect: %.2fms | Upload: %.2fms | Submit: %.2fms | TrisBuilt: %d | Day=%.2f",
                s_frameCounter, camPos.x, camPos.y, camPos.z,
                totalNear, totalMidFar, totalUltraFar, totalInstances, s_activeCacheCount, s_lastActiveBatches,
                s_lastCollectMs, uploadMs, submitMs, s_lastBuiltTris, dayStrength);
        }
    }

    // =========================================================================
    // Hook Implementations
    // =========================================================================

    // Hooked CGrassRenderer::DrawTriPlants (called at 0x005DB10F inside CPlantMgr::FlushTriPlantBuffer)
    void __cdecl Hooked_DrawTriPlants(PPTriPlant* triPlants, int numTris, RpAtomic** modelTab, void* ltm)
    {
        if (!Config::IsEnabled() || CGame::currArea != 0)
        {
            if (s_origDrawTriPlantsCall)
                reinterpret_cast<void(__cdecl*)(PPTriPlant*, int, RpAtomic**, void*)>(s_origDrawTriPlantsCall)(triPlants, numTris, modelTab, ltm);
        }
        // When EnhancedGrass is active outdoors, unified CBuilding pre-cache renders 0m..maxDist (suppresses vanilla 2D quads)
    }

    // Hooked CPlantMgr::Render (called at 0x0053E103 inside CRenderer::RenderEverythingBarRoads)
    void __cdecl Hooked_PlantMgrRender()
    {
        __try
        {
            EnhancedGrass::Process();

            if (!Config::IsEnabled() || CGame::currArea != 0)
            {
                s_lastRenderedTufts = 0;
                s_lastActiveBatches = 0;
                if (s_origPlantMgrRenderCall)
                    reinterpret_cast<void(__cdecl*)()>(s_origPlantMgrRenderCall)();
                return;
            }

            for (int s = 0; s < 16; ++s)
            {
                s_nearSlices[s].clear();
                s_midFarSlices[s].clear();
                s_ultraFarSlices[s].clear();
                s_nearSliceTotal[s] = 0;
                s_midFarSliceTotal[s] = 0;
                s_ultraFarSliceTotal[s] = 0;
            }

            // Unified 0m..maxDist zero-rebuild CBuilding cache collection (use CMatrix::up = camera forward axis in GTA SA!)
            const CVector camPos = TheCamera.GetPosition();
            CVector camFwd = TheCamera.m_matrix ? TheCamera.m_matrix->up : TheCamera.m_mCameraMatrix.up;
            CollectBuildingGrass(camPos, camFwd);

            // Render 3D instanced tufts (Two-Pass anti-aliased near + Low-LOD far)
            IDirect3DDevice9* device = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
            if (device)
            {
                RenderGrassBatches(device);
            }

            if (s_lastCollectMs > 4.5)
            {
                LogInfo("[HITCH WARN] Collect=%.2fms (BuiltTris=%d, ActiveCache=%zu, TotalTufts=%d)",
                    s_lastCollectMs, s_lastBuiltTris, s_activeCacheCount, s_lastRenderedTufts);
            }
        }
        __except(EXCEPTION_EXECUTE_HANDLER)
        {
            s_isCustomGrassActive = false;
        }
    }
}

// =============================================================================
// Public Interface
// =============================================================================

void EnhancedGrass::Initialize()
{
    if (s_initialized)
        return;

    LogInfo("=== EnhancedGrass v1.0.0 initializing ===");
    LogInfo("Log file path: %s", Config::GetLogPath().c_str());
    s_vehHandle = AddVectoredExceptionHandler(1, GrassVehHandler);

    // Hook 0x005DB10F (in CPlantMgr::FlushTriPlantBuffer -> call CGrassRenderer::DrawTriPlants)
    uint8_t* siteTri = reinterpret_cast<uint8_t*>(0x005DB10F);
    if (siteTri[0] == 0xE8)
    {
        DWORD oldProt = 0;
        if (VirtualProtect(siteTri, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            int32_t rel = *reinterpret_cast<int32_t*>(siteTri + 1);
            s_origDrawTriPlantsCall = 0x005DB114 + rel;
            int32_t newRel = reinterpret_cast<int32_t>(Hooked_DrawTriPlants) - 0x005DB114;
            *reinterpret_cast<int32_t*>(siteTri + 1) = newRel;
            VirtualProtect(siteTri, 5, oldProt, &oldProt);
            LogInfo("Hooked 0x005DB10F -> Hooked_DrawTriPlants (original target: 0x%08X, newRel: 0x%08X)", s_origDrawTriPlantsCall, newRel);
        }
        else
        {
            LogInfo("ERROR: VirtualProtect failed for 0x005DB10F");
        }
    }
    else
    {
        LogInfo("WARNING: Site 0x005DB10F opcode is not 0xE8 (found 0x%02X)", siteTri[0]);
    }

    // Hook 0x0053E103 (in CRenderer::RenderEverythingBarRoads -> call CPlantMgr::Render)
    uint8_t* siteRender = reinterpret_cast<uint8_t*>(0x0053E103);
    if (siteRender[0] == 0xE8)
    {
        DWORD oldProt = 0;
        if (VirtualProtect(siteRender, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            int32_t rel = *reinterpret_cast<int32_t*>(siteRender + 1);
            s_origPlantMgrRenderCall = 0x0053E108 + rel;
            int32_t newRel = reinterpret_cast<int32_t>(Hooked_PlantMgrRender) - 0x0053E108;
            *reinterpret_cast<int32_t*>(siteRender + 1) = newRel;
            VirtualProtect(siteRender, 5, oldProt, &oldProt);
            LogInfo("Hooked 0x0053E103 -> Hooked_PlantMgrRender (original target: 0x%08X, newRel: 0x%08X)", s_origPlantMgrRenderCall, newRel);
        }
        else
        {
            LogInfo("ERROR: VirtualProtect failed for 0x0053E103");
        }
    }
    else
    {
        LogInfo("WARNING: Site 0x0053E103 opcode is not 0xE8 (found 0x%02X)", siteRender[0]);
    }

    EnsureCustomGrassTxd();
    LogInfo("Initialization complete. Enabled=%d, OwnTexture=%d, Natural=%d, Density=%.2f",
        Config::IsEnabled() ? 1 : 0,
        Config::GetOwnTexture() ? 1 : 0,
        Config::GetNatural3DTuft() ? 1 : 0,
        Config::GetDensity());

    s_initialized = true;
}

void EnhancedGrass::Shutdown()
{
    if (!s_initialized)
        return;

    if (s_vehHandle)
    {
        RemoveVectoredExceptionHandler(s_vehHandle);
        s_vehHandle = nullptr;
    }

    LogInfo("EnhancedGrass shutting down...");

    // Restore 0x005DB10F
    if (s_origDrawTriPlantsCall != 0)
    {
        uint8_t* siteTri = reinterpret_cast<uint8_t*>(0x005DB10F);
        DWORD oldProt = 0;
        if (VirtualProtect(siteTri, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            int32_t origRel = static_cast<int32_t>(s_origDrawTriPlantsCall) - 0x005DB114;
            *reinterpret_cast<int32_t*>(siteTri + 1) = origRel;
            VirtualProtect(siteTri, 5, oldProt, &oldProt);
            LogInfo("Restored 0x005DB10F to 0x%08X", s_origDrawTriPlantsCall);
        }
        s_origDrawTriPlantsCall = 0;
    }

    // Restore 0x0053E103
    if (s_origPlantMgrRenderCall != 0)
    {
        uint8_t* siteRender = reinterpret_cast<uint8_t*>(0x0053E103);
        DWORD oldProt = 0;
        if (VirtualProtect(siteRender, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            int32_t origRel = static_cast<int32_t>(s_origPlantMgrRenderCall) - 0x0053E108;
            *reinterpret_cast<int32_t*>(siteRender + 1) = origRel;
            VirtualProtect(siteRender, 5, oldProt, &oldProt);
            LogInfo("Restored 0x0053E103 to 0x%08X", s_origPlantMgrRenderCall);
        }
        s_origPlantMgrRenderCall = 0;
    }

    OnLostDevice();

    for (int i = 0; i < 16; ++i)
    {
        s_highLodMeshes[i].Release();
        s_lowLodMeshes[i].Release();
        s_ultraFarMeshes[i].Release();
    }

    if (s_pVertexDecl) { s_pVertexDecl->Release(); s_pVertexDecl = nullptr; }
    if (s_pVS)         { s_pVS->Release();         s_pVS = nullptr; }
    if (s_pPS)         { s_pPS->Release();         s_pPS = nullptr; }
    if (s_pFarVS)      { s_pFarVS->Release();      s_pFarVS = nullptr; }
    if (s_pFarPS)      { s_pFarPS->Release();      s_pFarPS = nullptr; }

    if (s_pCustomGrassTxd)
    {
        RwTexDictionaryDestroy(s_pCustomGrassTxd);
        s_pCustomGrassTxd = nullptr;
    }

    s_grassCaches.clear();
    s_slotToCache.clear();
    s_freeCacheSlots.clear();
    s_activeCacheCount = 0;

    // Restore CPlantMgr::Update call if we NOPed it
    if (s_sampGrassNopped)
    {
        uint8_t* site = reinterpret_cast<uint8_t*>(0x0053C159);
        DWORD oldProt = 0;
        if (VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &oldProt))
        {
            memcpy(site, s_origPlantUpdateBytes, 5);
            VirtualProtect(site, 5, oldProt, &oldProt);
        }
        s_sampGrassNopped = false;
    }

    s_initialized = false;
    LogInfo("EnhancedGrass shutdown complete.");
}

void EnhancedGrass::Process()
{
    if (!s_initialized)
    {
        Initialize();
    }

    // Avoid wasting CPU in vanilla / ProperShaders CPlantMgr::Update (0x0053C159) while custom grass replaces it;
    // check site[0] == 0xE8 directly so late hooks installed after SAMP init are also bypassed cleanly.
    if (*reinterpret_cast<uintptr_t*>(0x00B6F5F0) != 0)
    {
        uint8_t* site = reinterpret_cast<uint8_t*>(0x0053C159);
        const bool wantEnabled = Config::IsEnabled();
        if (wantEnabled)
        {
            if (site[0] == 0xE8)
            {
                DWORD oldProt = 0;
                if (VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &oldProt))
                {
                    memcpy(s_origPlantUpdateBytes, site, 5);
                    memset(site, 0x90, 5);
                    VirtualProtect(site, 5, oldProt, &oldProt);
                    s_sampGrassNopped = true;
                    LogInfo("NOPed 0x0053C159: Bypassed redundant CPlantMgr::Update while active");
                }
            }
        }
        else if (s_sampGrassNopped)
        {
            if (site[0] == 0x90)
            {
                DWORD oldProt = 0;
                if (VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &oldProt))
                {
                    memcpy(site, s_origPlantUpdateBytes, 5);
                    VirtualProtect(site, 5, oldProt, &oldProt);
                    LogInfo("Restored 0x0053C159: Re-enabled CPlantMgr::Update while 3D Grass is disabled");
                }
            }
            s_sampGrassNopped = false;
        }
    }
}

void EnhancedGrass::OnLostDevice()
{
    if (s_pSavedStateBlock)
    {
        s_pSavedStateBlock->Release();
        s_pSavedStateBlock = nullptr;
    }
    if (s_pInstanceVB)
    {
        s_pInstanceVB->Release();
        s_pInstanceVB = nullptr;
        s_instanceVBCapacity = 0;
        s_instanceVBCursor = 0;
    }
}

void EnhancedGrass::OnResetDevice()
{
    // Instance buffer is dynamically recreated on demand in EnsureInstanceVB()
}

int EnhancedGrass::GetRenderedTuftCount()
{
    return s_lastRenderedTufts;
}

int EnhancedGrass::GetActiveBatchCount()
{
    return s_lastActiveBatches;
}

bool EnhancedGrass::IsCustomTxdLoaded()
{
    EnsureCustomGrassTxd();
    return s_pCustomGrassTxd != nullptr;
}
