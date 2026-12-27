#include "WorldProps.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace
{
    struct PropModelDef
    {
        const char* key;
        const char* label;
        const char* dffRelPath;
        const char* texRelPath;
        const char* rwTexName;
        bool        defaultWinterOnly;
        bool        keepAlpha;
    };

    constexpr PropModelDef kPropDefs[static_cast<int>(WorldPropType::Count)] = {
        { "snowman",     "Snowman",      "snowman\\Snowman.hdpet",         "snowman\\snowman.png",         "hd_snowmn", true,  false },
        { "neontree",    "Neon Tree",    "neontree\\NeonTree.hdpet",       "neontree\\neontree.png",       "hd_neontr", true,  false },
        { "xmastree",    "Xmas Tree",    "xmastree\\XmasTree1.hdpet",      "xmastree\\xmastree.png",      "hd_xmastr", true,  false },
        { "xmastree2",   "Xmas Tree 2",  "xmastree2\\XmasTree2.hdpet",     "xmastree2\\xmas_tree2.png",     "hd_xmst2",  true,  true  },
        { "reindeer",    "Reindeer",     "reindeer\\Reindeer.hdpet",       "reindeer\\reindeer.png",       "hd_reindr", true,  false },
        { "dronetree",   "Drone Tree",   "dronetree\\DroneTree.hdpet",     "dronetree\\dronetree.png",     "hd_drntr",  true,  false },
        { "gingerbread",  "Gingerbread",   "gingerbread\\Gingerbread.hdpet",   "gingerbread\\gingerbread.png",   "hd_ginger", true,  false },
        { "santasleigh",  "Santa Sleigh",  "santasleigh\\SantaSleigh.hdpet",   "santasleigh\\santasleigh.png",   "hd_sleigh", true,  false },
        { "bell",         "Xmas Bell",     "bell\\Bell.hdpet",                 "bell\\bell.png",                 "hd_bell",   true,  false },
        { "chubbysanta",  "Waving Santa",  "chubbysanta\\ChubbySanta.hdpet",   "chubbysanta\\chubbysanta.png",   "hd_csanta", true,  false },
        { "dronesnowman", "Drone Snowman", "dronesnowman\\DroneSnowman.hdpet", "dronesnowman\\dronesnowman.png", "hd_dsnow",  true,  false },
        { "woodentree",   "Wooden Tree",   "woodentree\\WoodenTree.hdpet",     "woodentree\\woodentree.png",     "hd_woodtr", true,  false },
        { "fairylights",  "Fairy Lights",  "fairylights\\FairyLights.hdpet",   "fairylights\\fairylights.png",   "hd_fairy",  true,  false },
        { "squarelamps",  "Square Lamps",  "squarelamps\\SquareLamps.hdpet",   "squarelamps\\squarelamps.png",   "hd_sqlmp",  true,  false },
        { "buntingflags", "Bunting Flags", "buntingflags\\BuntingFlags.hdpet", "buntingflags\\buntingflags.png", "hd_buntf",  true,  false },
        { "hangingstars", "Hanging Stars", "hangingstars\\HangingStars.hdpet", "hangingstars\\hangingstars.png", "hd_hstar",  true,  false },
        { "pinewreath",   "Pine Wreath",   "pinewreath\\PineWreath.hdpet",     "pinewreath\\pinewreath.png",     "hd_wreath", true,  false },
        { "iciclelights",  "Icicle Lights", "iciclelights\\IcicleLights.hdpet",   "iciclelights\\iciclelights.png",   "hd_icicle", true,  false },
        { "canale",        "Steam Drain",   "canale\\Canale.hdpet",               "canale\\canale.png",               "hd_canale", true,  true  },
        { "pslights",      "PS Neon",       "pslights\\PSLights.hdpet",           "pslights\\pslights.png",           "hd_psled",  false, false },
        { "garland",       "Garland",       "garland\\Garland.hdpet",             "garland\\garland.png",             "hd_garl",   true,  false },
        { "vinelights",    "Vine Lights",   "vinelights\\VineLights.hdpet",       "vinelights\\vinelights.png",       "hd_vine",   true,  false },
        { "colorglobes",   "Color Globes",  "colorglobes\\ColorGlobes.hdpet",     "colorglobes\\colorglobes.png",     "hd_cglob",  true,  false }
    };

    struct RwV3dRaw { float x, y, z; };
    struct RwMatrixRaw
    {
        RwV3dRaw right; uint32_t flags;
        RwV3dRaw up;    uint32_t pad1;
        RwV3dRaw at;    uint32_t pad2;
        RwV3dRaw pos;   uint32_t pad3;
    };
    struct RwMemoryRaw { uint8_t* start; uint32_t length; };
    struct PropGlowPoint
    {
        float   lx, ly, lz;
        float   radius;
        uint8_t r, g, b, alpha;
        float   phase;
        bool    isHero;
    };
    struct GlowVertex
    {
        float    x, y, z;
        D3DCOLOR color;
        float    u, v;
    };
    static constexpr DWORD kGlowFVF = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;

    typedef void(__cdecl* CCoronas_RegisterCoronaFn)(
        uint32_t id, void* attachTo, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
        const RwV3dRaw& posn, float radius, float farClip, int coronaType, int flareType,
        bool enableReflection, bool checkObstacles, int unused, float angle,
        bool longDistance, float nearClip, uint8_t fadeState, float fadeSpeed,
        bool onlyFromBelow, bool reflectionDelay);
    typedef void(__cdecl* CPointLights_AddLightFn)(
        uint8_t lightType, RwV3dRaw point, RwV3dRaw direction, float radius,
        float red, float green, float blue, uint8_t fogType, bool extraShadows, void* target);

    static CCoronas_RegisterCoronaFn g_pRegisterCorona = reinterpret_cast<CCoronas_RegisterCoronaFn>(0x006FC580);
    static CPointLights_AddLightFn   g_pAddPointLight  = reinterpret_cast<CPointLights_AddLightFn>(0x007000E0);
    struct RwRasterPartial
    {
        RwRasterPartial* parent;
        uint8_t*         cpPixels;
        uint8_t*         palette;
        int32_t          width;
        int32_t          height;
        int32_t          depth;
        int32_t          stride;
        int16_t          u, v;
        uint8_t          cType;
        uint8_t          cFlags;
        uint8_t          privateFlags;
        uint8_t          cFormat;
        uint8_t*         originalPixels;
        int32_t          originalWidth;
        int32_t          originalHeight;
        int32_t          originalStride;
        IDirect3DTexture9* pD3DTex;
    };
    struct RwTexturePartial
    {
        RwRasterPartial* raster;
        void*            dict;
        void*            lInDictionary[2];
        char             name[32];
        char             mask[32];
        uint32_t         filterAddressing;
        int32_t          refCount;
    };

    struct LoadedPropModel
    {
        IDirect3DTexture9*         pTex      = nullptr;
        uint32_t                   texW      = 0;
        uint32_t                   texH      = 0;
        RwTexturePartial*          pRwTex    = nullptr;
        void*                      pClump    = nullptr;
        std::vector<PropGlowPoint> glowPoints;
        float                      heroZMax  = 0.0f;
        uint8_t                    avgR = 255, avgG = 215, avgB = 140;
        bool                       attempted = false;
    };

    IDirect3DTexture9*    s_pGlowTex = nullptr;
    IDirect3DStateBlock9* s_pGlowSB  = nullptr;
    std::vector<GlowVertex> g_glowBatch;

    char g_moduleDir[MAX_PATH] = {};
    char g_gameRoot[MAX_PATH]  = {};
    char g_propsIniPath[MAX_PATH] = {};

    WorldProps::ResolveAssetFn   g_resolveAsset = nullptr;
    WorldProps::LoadManagedTexFn g_loadTex      = nullptr;
    WorldProps::LogFn            g_log          = nullptr;

    std::vector<WorldPropEntry> g_entries;
    LoadedPropModel g_models[static_cast<int>(WorldPropType::Count)];

    bool IsLikelyUserPtr(const void* p)
    {
        const uintptr_t v = reinterpret_cast<uintptr_t>(p);
        // Large-address-aware GTA can return valid RenderWare objects above 2 GB.
        static const uintptr_t upper = [] {
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            return reinterpret_cast<uintptr_t>(info.lpMaximumApplicationAddress);
        }();
        return v >= 0x00010000u && v <= upper;
    }

    bool IsFxSystemAlive(void* pFx)
    {
        if (!IsLikelyUserPtr(pFx))
            return false;
        void* cur = *reinterpret_cast<void**>(0x00A9AE80u + 0x0Cu + 0x04u); // g_fxMan.m_fxSystemList.first
        int guard = 0;
        while (IsLikelyUserPtr(cur) && guard++ < 4096)
        {
            if (cur == pFx)
                return true;
            cur = *reinterpret_cast<void**>(cur); // ListItem_c::next
        }
        return false;
    }

    void DestroyPropFx(WorldPropEntry& e)
    {
        if (!e.pFx)
            return;
        if (IsFxSystemAlive(e.pFx))
        {
            reinterpret_cast<void(__thiscall*)(void*, void*)>(0x004A9810)(
                reinterpret_cast<void*>(0x00A9AE80), e.pFx); // FxManager_c::DestroyFxSystem
        }
        e.pFx = nullptr;
    }

    void DestroyAllPropFx()
    {
        for (auto& e : g_entries)
            DestroyPropFx(e);
    }

    void EnsureCanaleFx(WorldPropEntry& e, const RwV3dRaw& fxPos)
    {
        if (e.pFx && !IsFxSystemAlive(e.pFx))
            e.pFx = nullptr;

        if (!e.pFx)
        {
            static char s_ventName[] = "vent2";
            RwV3dRaw posCopy = fxPos;
            void* pNew = reinterpret_cast<void* (__thiscall*)(void*, char*, RwV3dRaw*, void*, uint8_t)>(0x004A9BE0)(
                reinterpret_cast<void*>(0x00A9AE80), s_ventName, &posCopy, nullptr, 1); // FxManager_c::CreateFxSystem
            if (IsLikelyUserPtr(pNew))
            {
                reinterpret_cast<void(__thiscall*)(void*)>(0x004AA2F0)(pNew); // FxSystem_c::Play
                e.pFx = pNew;
            }
        }
        else
        {
            RwV3dRaw posCopy = fxPos;
            reinterpret_cast<void(__thiscall*)(void*, RwV3dRaw*)>(0x004AA660)(e.pFx, &posCopy); // FxSystem_c::SetOffsetPos
        }
    }

    bool ReadFileBytes(const char* path, std::vector<uint8_t>& out)
    {
        out.clear();
        FILE* f = nullptr;
        if (!path || fopen_s(&f, path, "rb") != 0 || !f)
            return false;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > 64 * 1024 * 1024)
        {
            fclose(f);
            return false;
        }
        out.resize(static_cast<size_t>(sz));
        size_t readBytes = fread(out.data(), 1, static_cast<size_t>(sz), f);
        fclose(f);
        if (readBytes != static_cast<size_t>(sz))
        {
            out.clear();
            return false;
        }
        return true;
    }

    bool ReadIniSectionBoolTrimmed(const char* path, const char* targetSec, const char* targetKey, bool defVal)
    {
        FILE* f = nullptr;
        if (!path || fopen_s(&f, path, "rb") != 0 || !f)
            return defVal;

        char line[512];
        bool inSec = false;
        bool result = defVal;
        while (fgets(line, sizeof(line), f))
        {
            char* s = line;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
            if (*s == '\0' || *s == ';' || *s == '#') continue;

            if (*s == '[')
            {
                char* end = strchr(s + 1, ']');
                if (end)
                {
                    *end = '\0';
                    inSec = (_stricmp(s + 1, targetSec) == 0);
                }
                continue;
            }

            if (inSec)
            {
                char* eq = strchr(s, '=');
                if (eq)
                {
                    *eq = '\0';
                    char* kEnd = eq - 1;
                    while (kEnd >= s && (*kEnd == ' ' || *kEnd == '\t')) *kEnd-- = '\0';
                    if (_stricmp(s, targetKey) == 0)
                    {
                        char* v = eq + 1;
                        while (*v == ' ' || *v == '\t') ++v;
                        result = (atoi(v) != 0);
                        break;
                    }
                }
            }
        }
        fclose(f);
        return result;
    }

    WorldPropType ParsePropType(const char* s)
    {
        if (!s) return WorldPropType::Snowman;
        for (int i = 0; i < static_cast<int>(WorldPropType::Count); ++i)
        {
            if (_stricmp(s, kPropDefs[i].key) == 0)
                return static_cast<WorldPropType>(i);
        }
        return WorldPropType::Snowman;
    }

    void* __cdecl PropSetMaterialTexCB(void* material, void* data)
    {
        if (material && IsLikelyUserPtr(material))
            reinterpret_cast<void* (__cdecl*)(void*, void*)>(0x0074DBC0)(material, data); // RpMaterialSetTexture
        return material;
    }

    void* __cdecl PropBindAtomicTexCB(void* atomic, void* data)
    {
        if (atomic && IsLikelyUserPtr(atomic))
        {
            void* geom = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(atomic) + 0x18); // RpAtomic::geometry
            if (geom && IsLikelyUserPtr(geom))
                reinterpret_cast<void* (__cdecl*)(void*, void* (__cdecl*)(void*, void*), void*)>(0x0074C790)(geom, &PropSetMaterialTexCB, data);
        }
        return atomic;
    }

    uint32_t g_lastSnowmanTint = 0;

    void* __cdecl PropSetMaterialTintCB(void* material, void* data)
    {
        if (material && IsLikelyUserPtr(material))
        {
            const uint32_t rgba = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
            *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(material) + 0x04) = rgba; // RpMaterial::color (RGBA)
            float* surf = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(material) + 0x0C); // RpMaterial::surfaceProps
            surf[0] = 0.82f; // ambient (high snow bounce so shadowed side matches SnowTrails ground snow)
            surf[2] = 1.00f; // diffuse
        }
        return material;
    }

    void* __cdecl PropApplyAtomicTintCB(void* atomic, void* data)
    {
        if (atomic && IsLikelyUserPtr(atomic))
        {
            void* geom = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(atomic) + 0x18);
            if (geom && IsLikelyUserPtr(geom))
            {
                *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(geom) + 0x08) |= 0x40u; // rpGEOMETRYMODULATEMATERIALCOLOR
                reinterpret_cast<void* (__cdecl*)(void*, void* (__cdecl*)(void*, void*), void*)>(0x0074C790)(
                    geom, &PropSetMaterialTintCB, data);
            }
        }
        return atomic;
    }

    void ReleaseGlowResources()
    {
        if (s_pGlowSB)
        {
            s_pGlowSB->Release();
            s_pGlowSB = nullptr;
        }
        if (s_pGlowTex)
        {
            s_pGlowTex->Release();
            s_pGlowTex = nullptr;
        }
    }

    bool EnsureGlowResources(IDirect3DDevice9* pDev)
    {
        if (!pDev || !IsLikelyUserPtr(pDev))
            return false;

        if (!s_pGlowTex)
        {
            const UINT sz = 64;
            if (FAILED(pDev->CreateTexture(sz, sz, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s_pGlowTex, nullptr)) || !s_pGlowTex)
                return false;

            D3DLOCKED_RECT lr = {};
            if (SUCCEEDED(s_pGlowTex->LockRect(0, &lr, nullptr, 0)) && lr.pBits)
            {
                for (UINT y = 0; y < sz; ++y)
                {
                    uint32_t* row = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(lr.pBits) + y * lr.Pitch);
                    const float dy = (static_cast<float>(y) + 0.5f) / static_cast<float>(sz) * 2.0f - 1.0f;
                    for (UINT x = 0; x < sz; ++x)
                    {
                        const float dx = (static_cast<float>(x) + 0.5f) / static_cast<float>(sz) * 2.0f - 1.0f;
                        const float r2 = dx * dx + dy * dy;
                        float a = 0.0f;
                        if (r2 < 1.0f)
                        {
                            // Smooth core + soft outer bloom fading cleanly to 0 at circle edge
                            const float edgeFade = (1.0f - r2) * (1.0f - r2);
                            const float core = expf(-r2 * 18.0f) * 0.70f;
                            const float halo = expf(-r2 * 4.2f) * 0.52f;
                            a = std::clamp((core + halo) * edgeFade, 0.0f, 1.0f);
                        }
                        const uint32_t ia = static_cast<uint32_t>(a * 255.0f + 0.5f);
                        row[x] = (ia << 24) | 0x00FFFFFFu;
                    }
                }
                s_pGlowTex->UnlockRect(0);
            }
        }

        if (!s_pGlowSB)
        {
            if (FAILED(pDev->CreateStateBlock(D3DSBT_ALL, &s_pGlowSB)))
                s_pGlowSB = nullptr;
        }
        return s_pGlowTex != nullptr;
    }

    bool FindRwChunk(const uint8_t* buf, size_t len, uint32_t targetType, size_t startOff, size_t endOff, size_t& outOff, uint32_t& outSize)
    {
        size_t o = startOff;
        if (endOff > len) endOff = len;
        while (o + 12 <= endOff)
        {
            uint32_t ct = *reinterpret_cast<const uint32_t*>(buf + o);
            uint32_t cs = *reinterpret_cast<const uint32_t*>(buf + o + 4);
            if (ct == targetType)
            {
                outOff = o;
                outSize = cs;
                return true;
            }
            if (o + 12 + cs > endOff)
                break;
            o += 12 + cs;
        }
        return false;
    }

    void ExtractGlowPointsFromDff(int typeIdx, const std::vector<uint8_t>& dffBuf, LoadedPropModel& model)
    {
        model.glowPoints.clear();
        model.heroZMax = 0.0f;

        const WorldPropType type = static_cast<WorldPropType>(typeIdx);
        if (type == WorldPropType::Snowman || type == WorldPropType::XmasTree)
            return;

        size_t co = 0, go = 0, geo = 0, so = 0;
        uint32_t csz = 0, gsz = 0, gesz = 0, ssz = 0;
        if (!FindRwChunk(dffBuf.data(), dffBuf.size(), 0x0010u, 0, dffBuf.size(), co, csz)) return;
        if (!FindRwChunk(dffBuf.data(), dffBuf.size(), 0x001Au, co + 12, co + 12 + csz, go, gsz)) return;
        if (!FindRwChunk(dffBuf.data(), dffBuf.size(), 0x000Fu, go + 28, go + 12 + gsz, geo, gesz)) return;
        if (!FindRwChunk(dffBuf.data(), dffBuf.size(), 0x0001u, geo + 12, geo + 12 + gesz, so, ssz)) return;
        if (so + 28 > dffBuf.size()) return;

        const uint8_t* gp = dffBuf.data() + so + 12;
        const uint32_t flags = *reinterpret_cast<const uint32_t*>(gp + 0);
        const uint32_t nt    = *reinterpret_cast<const uint32_t*>(gp + 4);
        const uint32_t nv    = *reinterpret_cast<const uint32_t*>(gp + 8);
        size_t off = 16;

        const bool hasPrelit = (flags & 0x08u) != 0;
        const uint8_t* prelitPtr = hasPrelit ? (gp + off) : nullptr;
        if (hasPrelit) off += static_cast<size_t>(nv) * 4;

        uint32_t numUvs = (flags >> 16) & 0xFFu;
        if (numUvs == 0 && (flags & 0x04u)) numUvs = 1;
        const float* uvPtr = (numUvs > 0) ? reinterpret_cast<const float*>(gp + off) : nullptr;
        off += static_cast<size_t>(numUvs) * nv * 8;
        off += static_cast<size_t>(nt) * 8 + 24;
        if (off + static_cast<size_t>(nv) * 12 > ssz) return;
        const float* posPtr = reinterpret_cast<const float*>(gp + off);

        // Read mip 0 pixels once if needed (XmasTree2 / NeonTree)
        std::vector<uint32_t> texPixels;
        if ((type == WorldPropType::XmasTree2 || type == WorldPropType::NeonTree ||
             type == WorldPropType::WoodenTree || type == WorldPropType::VineLights) &&
            model.pTex && model.texW > 0 && model.texH > 0)
        {
            D3DLOCKED_RECT lr = {};
            if (SUCCEEDED(model.pTex->LockRect(0, &lr, nullptr, D3DLOCK_READONLY)) && lr.pBits)
            {
                texPixels.resize(static_cast<size_t>(model.texW) * model.texH);
                for (uint32_t y = 0; y < model.texH; ++y)
                {
                    const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(lr.pBits) + y * lr.Pitch);
                    memcpy(&texPixels[static_cast<size_t>(y) * model.texW], srcRow, static_cast<size_t>(model.texW) * 4);
                }
                model.pTex->UnlockRect(0);
            }
        }
        auto sampleTex = [&](float u, float v, uint8_t& outR, uint8_t& outG, uint8_t& outB) {
            if (texPixels.empty()) { outR = outG = outB = 255; return; }
            u = u - floorf(u); v = v - floorf(v);
            uint32_t px = std::min<uint32_t>(model.texW - 1, static_cast<uint32_t>(u * model.texW));
            uint32_t py = std::min<uint32_t>(model.texH - 1, static_cast<uint32_t>(v * model.texH));
            uint32_t argb = texPixels[static_cast<size_t>(py) * model.texW + px];
            outR = static_cast<uint8_t>((argb >> 16) & 0xFF);
            outG = static_cast<uint8_t>((argb >> 8) & 0xFF);
            outB = static_cast<uint8_t>(argb & 0xFF);
        };

        uint64_t sumR = 0, sumG = 0, sumB = 0;
        if (type == WorldPropType::Reindeer || type == WorldPropType::DroneTree ||
            type == WorldPropType::Gingerbread || type == WorldPropType::SantaSleigh ||
            type == WorldPropType::Bell || type == WorldPropType::ChubbySanta ||
            type == WorldPropType::DroneSnowman)
        {
            if (!hasPrelit) return;
            const float radBoost = (type == WorldPropType::DroneSnowman) ? 1.45f : 1.0f;
            for (uint32_t d = 0; d + 11 < nv; d += 12)
            {
                float sx = 0.0f, sy = 0.0f, sz = 0.0f;
                for (uint32_t k = 0; k < 12; ++k)
                {
                    const float* p = posPtr + (d + k) * 3;
                    sx += p[0]; sy += p[1]; sz += p[2];
                }
                const uint8_t r = prelitPtr[d * 4 + 0];
                const uint8_t g = prelitPtr[d * 4 + 1];
                const uint8_t b = prelitPtr[d * 4 + 2];
                const float lum = 0.299f * r + 0.587f * g + 0.114f * b;

                PropGlowPoint gpPt;
                gpPt.lx = sx / 12.0f;
                gpPt.ly = sy / 12.0f;
                gpPt.lz = sz / 12.0f;
                const bool isRedAccent = (r > 190 && g < 90 && b < 90);
                const bool isBrightGold = (r > 180 && g > 140);
                const bool isGreenEye = (g > 180 && r < 100);
                gpPt.radius = ((isRedAccent || isGreenEye) ? 0.34f : (isBrightGold ? 0.28f : 0.23f)) * radBoost;
                gpPt.r = r; gpPt.g = g; gpPt.b = b;
                gpPt.alpha = static_cast<uint8_t>(std::clamp(115.0f + lum * 0.52f, 115.0f, 235.0f));
                gpPt.phase = static_cast<float>((d / 12) % 37) * 0.41f;
                gpPt.isHero = (type == WorldPropType::Reindeer || type == WorldPropType::SantaSleigh || type == WorldPropType::Bell)
                              ? isRedAccent
                              : (gpPt.lz > model.heroZMax - 0.1f && (isBrightGold || isRedAccent));
                if (gpPt.lz > model.heroZMax) model.heroZMax = gpPt.lz;
                model.glowPoints.push_back(gpPt);
                sumR += r; sumG += g; sumB += b;
            }
        }
        else if (type == WorldPropType::WoodenTree && uvPtr)
        {
            for (uint32_t i = 0; i < nv; ++i)
            {
                const float u = uvPtr[i * 2 + 0], v = uvPtr[i * 2 + 1];
                if (v < 0.50f) continue; // bottom atlas half = fairy lights mesh
                uint8_t r = 255, g = 255, b = 255;
                sampleTex(u, v, r, g, b);
                const uint8_t mx = (std::max)(r, (std::max)(g, b));
                const uint8_t mn = (std::min)(r, (std::min)(g, b));
                if (mx < 140 || (mx - mn) < 35) continue; // skip neutral white/gray wire cord
                const float* p = posPtr + i * 3;
                bool merged = false;
                for (const auto& ex : model.glowPoints)
                {
                    const float dx = ex.lx - p[0], dy = ex.ly - p[1], dz = ex.lz - p[2];
                    if (dx * dx + dy * dy + dz * dz < 0.15f * 0.15f) { merged = true; break; }
                }
                if (merged) continue;
                PropGlowPoint gpPt;
                gpPt.lx = p[0]; gpPt.ly = p[1]; gpPt.lz = p[2];
                gpPt.r = r; gpPt.g = g; gpPt.b = b;
                gpPt.radius = 0.25f;
                gpPt.alpha  = 205;
                gpPt.phase  = static_cast<float>(model.glowPoints.size()) * 0.67f;
                gpPt.isHero = (p[2] > 3.70f);
                model.glowPoints.push_back(gpPt);
                sumR += r; sumG += g; sumB += b;
            }
        }
        else if (type == WorldPropType::XmasTree2 && uvPtr && prelitPtr)
        {
            for (uint32_t i = 0; i < nv; ++i)
            {
                if (prelitPtr[i * 4 + 0] < 230) continue;
                const float u = uvPtr[i * 2 + 0];
                const float v = uvPtr[i * 2 + 1];
                // Cell 15 swatches: blue/green/red lights (row 0-1) & gold star (row 2 col 3)
                if (u < 0.75f || v < 0.75f) continue;
                uint8_t r = 255, g = 255, b = 255;
                sampleTex(u, v, r, g, b);
                // Ignore white ice baubles (high r,g,b near 200) or silver metal; pick vivid colored bulbs & gold star
                if (r > 180 && g > 180 && b > 180) continue;
                const float* p = posPtr + i * 3;
                bool merged = false;
                for (const auto& ex : model.glowPoints)
                {
                    const float dx = ex.lx - p[0], dy = ex.ly - p[1], dz = ex.lz - p[2];
                    if (dx * dx + dy * dy + dz * dz < 0.16f * 0.16f) { merged = true; break; }
                }
                if (merged) continue;
                PropGlowPoint gpPt;
                gpPt.lx = p[0]; gpPt.ly = p[1]; gpPt.lz = p[2];
                gpPt.r = r; gpPt.g = g; gpPt.b = b;
                const bool isStar = (p[2] > 5.75f);
                gpPt.radius = isStar ? 0.55f : 0.28f;
                gpPt.alpha  = isStar ? 215 : 185;
                gpPt.phase  = static_cast<float>(model.glowPoints.size()) * 0.73f;
                gpPt.isHero = isStar;
                model.glowPoints.push_back(gpPt);
                sumR += r; sumG += g; sumB += b;
            }
        }
        else if ((type == WorldPropType::FairyLights || type == WorldPropType::SquareLamps ||
                  type == WorldPropType::HangingStars || type == WorldPropType::PineWreath ||
                  type == WorldPropType::IcicleLights || type == WorldPropType::PSLights) && uvPtr && prelitPtr)
        {
            struct EmissiveCluster { float sx, sy, sz; int cnt; uint8_t r, g, b; };
            std::vector<EmissiveCluster> clusters;
            const float mergeRadSq = (type == WorldPropType::IcicleLights) ? (0.09f * 0.09f)
                                   : ((type == WorldPropType::PineWreath) ? (0.24f * 0.24f) : (0.42f * 0.42f));
            for (uint32_t i = 0; i < nv; ++i)
            {
                const float u = uvPtr[i * 2 + 0], v = uvPtr[i * 2 + 1];
                if (u < 0.50f || v < 0.50f) continue; // only tagged emissive elements
                const float* p = posPtr + i * 3;
                bool matched = false;
                for (auto& c : clusters)
                {
                    const float cx = c.sx / c.cnt, cy = c.sy / c.cnt, cz = c.sz / c.cnt;
                    const float dx = cx - p[0], dy = cy - p[1], dz = cz - p[2];
                    if (dx * dx + dy * dy + dz * dz < mergeRadSq)
                    {
                        c.sx += p[0]; c.sy += p[1]; c.sz += p[2]; ++c.cnt;
                        matched = true;
                        break;
                    }
                }
                if (!matched)
                {
                    clusters.push_back({ p[0], p[1], p[2], 1,
                        prelitPtr[i * 4 + 0], prelitPtr[i * 4 + 1], prelitPtr[i * 4 + 2] });
                }
            }
            const float baseRad = (type == WorldPropType::HangingStars) ? 0.42f
                                : ((type == WorldPropType::SquareLamps || type == WorldPropType::PSLights) ? 0.36f
                                : ((type == WorldPropType::PineWreath) ? 0.23f
                                : ((type == WorldPropType::IcicleLights) ? 0.16f : 0.24f)));
            for (size_t ci = 0; ci < clusters.size(); ++ci)
            {
                const EmissiveCluster& c = clusters[ci];
                PropGlowPoint gpPt;
                gpPt.lx = c.sx / c.cnt;
                gpPt.ly = c.sy / c.cnt;
                gpPt.lz = c.sz / c.cnt;
                gpPt.r = c.r; gpPt.g = c.g; gpPt.b = c.b;
                gpPt.radius = baseRad;
                gpPt.alpha  = (type == WorldPropType::IcicleLights) ? 115
                            : ((type == WorldPropType::SquareLamps || type == WorldPropType::PSLights) ? 185
                            : ((type == WorldPropType::PineWreath) ? 190 : 205));
                gpPt.phase  = static_cast<float>(ci) * 0.85f;
                gpPt.isHero = (type == WorldPropType::IcicleLights) ? ((ci % 16) == 0)
                            : ((type == WorldPropType::PineWreath) ? ((ci % 4) == 0) : true);
                model.glowPoints.push_back(gpPt);
                sumR += c.r; sumG += c.g; sumB += c.b;
            }
        }
        else if (type == WorldPropType::Garland && uvPtr)
        {
            struct GlobeCluster { float sx, sy, sz; int cnt; uint8_t r, g, b; };
            std::vector<GlobeCluster> clusters;
            const float mergeRadSq = 0.16f * 0.16f;
            for (uint32_t i = 0; i < nv; ++i)
            {
                const float v = uvPtr[i * 2 + 1];
                uint8_t r = 0, g = 0, b = 0;
                if (v >= 0.22f && v <= 0.38f)      { r = 255; g = 58;  b = 46; } // Red ornament
                else if (v >= 0.42f && v <= 0.58f) { r = 255; g = 200; b = 52; } // Gold ornament
                else continue;

                const float* p = posPtr + i * 3;
                bool matched = false;
                for (auto& c : clusters)
                {
                    const float cx = c.sx / c.cnt, cy = c.sy / c.cnt, cz = c.sz / c.cnt;
                    const float dx = cx - p[0], dy = cy - p[1], dz = cz - p[2];
                    if (dx * dx + dy * dy + dz * dz < mergeRadSq)
                    {
                        c.sx += p[0]; c.sy += p[1]; c.sz += p[2]; ++c.cnt;
                        matched = true;
                        break;
                    }
                }
                if (!matched)
                    clusters.push_back({ p[0], p[1], p[2], 1, r, g, b });
            }
            for (size_t ci = 0; ci < clusters.size(); ++ci)
            {
                const GlobeCluster& c = clusters[ci];
                PropGlowPoint gpPt;
                gpPt.lx = c.sx / c.cnt;
                gpPt.ly = c.sy / c.cnt;
                gpPt.lz = c.sz / c.cnt;
                gpPt.r = c.r; gpPt.g = c.g; gpPt.b = c.b;
                gpPt.radius = 0.095f;
                gpPt.alpha  = 115;
                gpPt.phase  = static_cast<float>(ci) * 0.85f;
                gpPt.isHero = ((ci % 16) == 0);
                model.glowPoints.push_back(gpPt);
                sumR += c.r; sumG += c.g; sumB += c.b;
            }
        }
        else if (type == WorldPropType::VineLights && uvPtr)
        {
            struct VineBulb { float sx, sy, sz; int cnt; uint8_t r, g, b; };
            std::vector<VineBulb> clusters;
            const float mergeRadSq = 0.08f * 0.08f;
            for (uint32_t i = 0; i < nv; ++i)
            {
                const float u = uvPtr[i * 2 + 0], v = uvPtr[i * 2 + 1];
                uint8_t r = 0, g = 0, b = 0;
                sampleTex(u, v, r, g, b);
                const uint8_t mx = (std::max)(r, (std::max)(g, b));
                const uint8_t mn = (std::min)(r, (std::min)(g, b));
                if (mx < 160 || (mx - mn) < 75) continue;

                const float* p = posPtr + i * 3;
                bool matched = false;
                for (auto& c : clusters)
                {
                    const float cx = c.sx / c.cnt, cy = c.sy / c.cnt, cz = c.sz / c.cnt;
                    const float dx = cx - p[0], dy = cy - p[1], dz = cz - p[2];
                    if (dx * dx + dy * dy + dz * dz < mergeRadSq)
                    {
                        c.sx += p[0]; c.sy += p[1]; c.sz += p[2]; ++c.cnt;
                        matched = true;
                        break;
                    }
                }
                if (!matched)
                    clusters.push_back({ p[0], p[1], p[2], 1, r, g, b });
            }
            for (size_t ci = 0; ci < clusters.size(); ++ci)
            {
                const VineBulb& c = clusters[ci];
                PropGlowPoint gpPt;
                gpPt.lx = c.sx / c.cnt;
                gpPt.ly = c.sy / c.cnt;
                gpPt.lz = c.sz / c.cnt;
                gpPt.r = c.r; gpPt.g = c.g; gpPt.b = c.b;
                gpPt.radius = 0.085f;
                gpPt.alpha  = 140;
                gpPt.phase  = static_cast<float>(ci) * 0.65f;
                gpPt.isHero = ((ci % 8) == 0);
                model.glowPoints.push_back(gpPt);
                sumR += c.r; sumG += c.g; sumB += c.b;
            }
        }
        else if (type == WorldPropType::ColorGlobes && uvPtr)
        {
            struct OrbCluster { float sx, sy, sz; int cnt; };
            std::vector<OrbCluster> clusters;
            const float mergeRadSq = 0.40f * 0.40f;
            for (uint32_t i = 0; i < nv; ++i)
            {
                const float v = uvPtr[i * 2 + 1];
                if (v < 0.68f || v > 0.94f) continue; // Band 2 = 14 dark smoked-glass globes
                const float* p = posPtr + i * 3;
                bool matched = false;
                for (auto& c : clusters)
                {
                    const float cx = c.sx / c.cnt, cy = c.sy / c.cnt, cz = c.sz / c.cnt;
                    const float dx = cx - p[0], dy = cy - p[1], dz = cz - p[2];
                    if (dx * dx + dy * dy + dz * dz < mergeRadSq)
                    {
                        c.sx += p[0]; c.sy += p[1]; c.sz += p[2]; ++c.cnt;
                        matched = true;
                        break;
                    }
                }
                if (!matched)
                    clusters.push_back({ p[0], p[1], p[2], 1 });
            }
            for (size_t ci = 0; ci < clusters.size(); ++ci)
            {
                const OrbCluster& c = clusters[ci];
                PropGlowPoint gpPt;
                gpPt.lx = c.sx / c.cnt;
                gpPt.ly = c.sy / c.cnt;
                gpPt.lz = c.sz / c.cnt;
                gpPt.r = 255; gpPt.g = 190; gpPt.b = 90;
                gpPt.radius = 0.26f;
                gpPt.alpha  = 255;
                gpPt.phase  = static_cast<float>(ci);
                gpPt.isHero = true; // Every lit globe gets native GTA Reindeer-style corona flare!
                model.glowPoints.push_back(gpPt);
                sumR += 255; sumG += 190; sumB += 120;
            }
        }
        else if (type == WorldPropType::NeonTree && uvPtr)
        {
            for (uint32_t i = 0; i < nv; ++i)
            {
                const float* p = posPtr + i * 3;
                const float u = uvPtr[i * 2 + 0], v = uvPtr[i * 2 + 1];
                uint8_t r = 255, g = 255, b = 255;
                sampleTex(u, v, r, g, b);
                const uint8_t mx = (std::max)(r, (std::max)(g, b));
                const uint8_t mn = (std::min)(r, (std::min)(g, b));
                if (mx < 155 || (mx - mn) < 55) continue; // pick vivid glowing neon strokes & star
                bool merged = false;
                for (const auto& ex : model.glowPoints)
                {
                    const float dx = ex.lx - p[0], dy = ex.ly - p[1], dz = ex.lz - p[2];
                    if (dx * dx + dy * dy + dz * dz < 0.34f * 0.34f) { merged = true; break; }
                }
                if (merged) continue;
                PropGlowPoint gpPt;
                gpPt.lx = p[0]; gpPt.ly = p[1]; gpPt.lz = p[2];
                gpPt.r = r; gpPt.g = g; gpPt.b = b;
                const bool isStar = (p[2] > 2.95f);
                gpPt.radius = isStar ? 0.50f : 0.32f;
                gpPt.alpha  = isStar ? 195 : 135;
                gpPt.phase  = static_cast<float>(model.glowPoints.size()) * 0.55f;
                gpPt.isHero = isStar;
                model.glowPoints.push_back(gpPt);
                sumR += r; sumG += g; sumB += b;
            }
        }

        if (!model.glowPoints.empty())
        {
            const uint64_t cnt = model.glowPoints.size();
            model.avgR = static_cast<uint8_t>(std::clamp<uint64_t>(sumR / cnt, 40, 255));
            model.avgG = static_cast<uint8_t>(std::clamp<uint64_t>(sumG / cnt, 40, 255));
            model.avgB = static_cast<uint8_t>(std::clamp<uint64_t>(sumB / cnt, 40, 255));
        }
    }

    void UnloadModel(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(WorldPropType::Count))
            return;
        LoadedPropModel& m = g_models[idx];
        if (m.pClump)
        {
            if (IsLikelyUserPtr(m.pClump))
            {
                reinterpret_cast<void* (__cdecl*)(void*, void* (__cdecl*)(void*, void*), void*)>(0x00749B70)(
                    m.pClump, &PropBindAtomicTexCB, nullptr);
                reinterpret_cast<int (__cdecl*)(void*)>(0x0074A310)(m.pClump); // RpClumpDestroy
            }
            m.pClump = nullptr;
        }
        if (m.pRwTex)
        {
            if (IsLikelyUserPtr(m.pRwTex))
            {
                // The raster owns the AddRef from loading. Keep it attached
                // for RwRasterDestroy to release, even if materials outlive us.
                reinterpret_cast<int (__cdecl*)(void*)>(0x007F3820)(m.pRwTex); // RwTextureDestroy
            }
            m.pRwTex = nullptr;
        }
        if (m.pTex)
        {
            m.pTex->Release();
            m.pTex = nullptr;
        }
        m.glowPoints.clear();
        m.attempted = false;
        if (idx == static_cast<int>(WorldPropType::Snowman))
            g_lastSnowmanTint = 0;
    }

    bool LoadPropModel(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(WorldPropType::Count))
            return false;
        LoadedPropModel& m = g_models[idx];
        if (m.pClump)
            return true;
        if (m.attempted || !g_resolveAsset || !g_loadTex)
            return false;
        m.attempted = true;
        MEMORYSTATUSEX available{};
        available.dwLength = sizeof(available);
        if (GlobalMemoryStatusEx(&available) && available.ullAvailVirtual < 128ull * 1024 * 1024)
            return false;

        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        if (!pDev || !IsLikelyUserPtr(pDev))
            return false;

        const PropModelDef& def = kPropDefs[idx];
        char texPath[MAX_PATH] = {}, dffPath[MAX_PATH] = {};
        if (!g_resolveAsset(def.texRelPath, texPath, sizeof(texPath)) ||
            !g_resolveAsset(def.dffRelPath, dffPath, sizeof(dffPath)))
        {
            return false;
        }

        std::vector<uint8_t> dffBuf;
        if (!ReadFileBytes(dffPath, dffBuf) || dffBuf.empty())
            return false;

        m.pTex = g_loadTex(pDev, texPath, &m.texW, &m.texH, def.keepAlpha);
        if (!m.pTex)
            return false;

        const int32_t rwFmt = def.keepAlpha ? (0x04 | 0x0500) : (0x04 | 0x0600); // rwRASTERFORMAT8888 / 888
        RwRasterPartial* raster = reinterpret_cast<RwRasterPartial* (__cdecl*)(int32_t, int32_t, int32_t, int32_t)>(0x007FB230)(
            16, 16, 32, rwFmt);
        if (!raster)
        {
            return false;
        }
        if (raster->pD3DTex && IsLikelyUserPtr(raster->pD3DTex))
            raster->pD3DTex->Release();
        m.pTex->AddRef();
        raster->pD3DTex = m.pTex;
        raster->width   = static_cast<int32_t>(m.texW);
        raster->height  = static_cast<int32_t>(m.texH);
        raster->depth   = 32;
        raster->stride  = static_cast<int32_t>(m.texW * 4);
        raster->cFormat = static_cast<uint8_t>((raster->cFormat & 0xF0u) | 0x05u);
        const int32_t rwD3D9RasOff = *reinterpret_cast<const int32_t*>(0x00B4E9E0);
        if (rwD3D9RasOff > 0 && rwD3D9RasOff < 0x200)
            *(reinterpret_cast<uint8_t*>(raster) + rwD3D9RasOff + 8) = 0;

        m.pRwTex = reinterpret_cast<RwTexturePartial* (__cdecl*)(RwRasterPartial*)>(0x007F37C0)(raster);
        if (!m.pRwTex)
        {
            reinterpret_cast<int (__cdecl*)(RwRasterPartial*)>(0x007FB020)(raster);
            return false;
        }
        reinterpret_cast<void* (__cdecl*)(void*, const char*)>(0x007F38A0)(m.pRwTex, def.rwTexName);
        m.pRwTex->filterAddressing = (m.pRwTex->filterAddressing & ~0xFFu) | 0x06u;

        RwMemoryRaw mem = { dffBuf.data(), static_cast<uint32_t>(dffBuf.size()) };
        void* stream = reinterpret_cast<void* (__cdecl*)(int, int, void*)>(0x007ECEF0)(3 /*rwSTREAMMEMORY*/, 1 /*rwSTREAMREAD*/, &mem);
        if (!stream)
        {
            return false;
        }

        uint32_t chunkLen = 0, chunkVer = 0;
        void* clump = nullptr;
        if (reinterpret_cast<int (__cdecl*)(void*, uint32_t, uint32_t*, uint32_t*)>(0x007ED2D0)(stream, 0x10u, &chunkLen, &chunkVer))
            clump = reinterpret_cast<void* (__cdecl*)(void*)>(0x0074B420)(stream);
        reinterpret_cast<int (__cdecl*)(void*, void*)>(0x007ECE20)(stream, nullptr);

        if (!clump || !IsLikelyUserPtr(clump))
        {
            return false;
        }

        m.pClump = clump;
        reinterpret_cast<void* (__cdecl*)(void*, void* (__cdecl*)(void*, void*), void*)>(0x00749B70)(
            m.pClump, &PropBindAtomicTexCB, m.pRwTex);

        if (idx == static_cast<int>(WorldPropType::Snowman))
        {
            g_lastSnowmanTint = 0;
            reinterpret_cast<void* (__cdecl*)(void*, void* (__cdecl*)(void*, void*), void*)>(0x00749B70)(
                m.pClump, &PropApplyAtomicTintCB, reinterpret_cast<void*>(static_cast<uintptr_t>(0xFFFFFFFFu)));
        }

        ExtractGlowPointsFromDff(idx, dffBuf, m);

        if (g_log)
        {
            g_log("[HDacc] Lazy-loaded prop '%s' clump=%p (%ux%u, dff=%uB, glows=%u)\n",
                def.label, m.pClump, m.texW, m.texH, static_cast<unsigned>(dffBuf.size()),
                static_cast<unsigned>(m.glowPoints.size()));
        }
        return true;
    }

    bool EnsureModelLoaded(int idx)
    {
        auto& m = g_models[idx]; // RenderAll checks the prop type.
        if (m.pClump) return true;
        if (m.attempted) return false;
        try {
            if (LoadPropModel(idx)) return true;
        } catch (const std::bad_alloc&) {
            if (g_log) g_log("[HDacc] Allocation failed for %s\n", kPropDefs[idx].key);
        }
        // UnloadModel clears attempted for normal stream-out. On failure
        // suppress every instance of this type until it leaves the area.
        UnloadModel(idx);
        m.attempted = true;
        if (g_log) g_log("[HDacc] Skipping %s until stream-out or reset\n", kPropDefs[idx].key);
        return false;
    }

    float FindGroundZSafe(float x, float y, float z)
    {
        bool hit = false;
        float gz = reinterpret_cast<float (__cdecl*)(float, float, float, bool*, void**)>(0x005696C0)(
            x, y, z + 1.5f, &hit, nullptr);
        if (hit && fabsf(gz - z) < 12.0f)
            return gz;
        return z;
    }
}

namespace WorldProps
{
    void Initialize(const char* moduleDir, const char* gameRoot,
                    ResolveAssetFn resolveFn, LoadManagedTexFn loadTexFn, LogFn logFn)
    {
        if (moduleDir && moduleDir[0])
            snprintf(g_moduleDir, sizeof(g_moduleDir), "%s", moduleDir);
        else
            strcpy_s(g_moduleDir, ".");

        if (gameRoot && gameRoot[0])
            snprintf(g_gameRoot, sizeof(g_gameRoot), "%s", gameRoot);

        g_resolveAsset = resolveFn;
        g_loadTex      = loadTexFn;
        g_log          = logFn;

        snprintf(g_propsIniPath, sizeof(g_propsIniPath), "%s\\world_props.ini", g_moduleDir);
        LoadFromIni();
    }

    const char* GetIniPath()
    {
        return g_propsIniPath;
    }

    bool IsWinterActive()
    {
        static DWORD s_lastCheckTick = 0;
        static bool  s_cachedWinter  = false;
        static char  s_extrasIni[MAX_PATH] = {};
        static char  s_mmIni[MAX_PATH]     = {};
        typedef bool(__cdecl* GetDecorFn)();
        static GetDecorFn s_getDecorFn = nullptr;
        static bool       s_mmLookedUp = false;

        const DWORD now = GetTickCount();
        if (s_lastCheckTick != 0 && (now - s_lastCheckTick) < 1000u)
            return s_cachedWinter;
        s_lastCheckTick = now;

        if (s_extrasIni[0] == '\0' && g_gameRoot[0] != '\0')
        {
            snprintf(s_extrasIni, sizeof(s_extrasIni), "%s\\modloader\\Proper Shaders\\settings\\ProperShaders - Extras.ini", g_gameRoot);
            if (GetFileAttributesA(s_extrasIni) == INVALID_FILE_ATTRIBUTES)
                snprintf(s_extrasIni, sizeof(s_extrasIni), "%s\\ProperShaders - Extras.ini", g_gameRoot);
        }
        if (s_mmIni[0] == '\0' && g_gameRoot[0] != '\0')
        {
            snprintf(s_mmIni, sizeof(s_mmIni), "%s\\modloader\\ASI mods (by moduri.ro)\\ModManager\\ModManager.ini", g_gameRoot);
            if (GetFileAttributesA(s_mmIni) == INVALID_FILE_ATTRIBUTES)
                snprintf(s_mmIni, sizeof(s_mmIni), "%s\\ModManager.ini", g_gameRoot);
        }

        const bool psWinter = ReadIniSectionBoolTrimmed(s_extrasIni, "SnowCoverage", "Enabled", false);
        if (!psWinter)
        {
            s_cachedWinter = false;
            return false;
        }

        if (!s_mmLookedUp)
        {
            s_mmLookedUp = true;
            if (HMODULE hMm = GetModuleHandleA("ModManager.asi"))
                s_getDecorFn = reinterpret_cast<GetDecorFn>(GetProcAddress(hMm, "Moduri_GetWinterDecorEnabled"));
        }

        const bool decorOn = s_getDecorFn
            ? s_getDecorFn()
            : ReadIniSectionBoolTrimmed(s_mmIni, "Season", "WinterDecor", true);

        s_cachedWinter = psWinter && decorOn;
        return s_cachedWinter;
    }

    bool LoadFromIni()
    {
        DestroyAllPropFx();
        g_entries.clear();
        FILE* f = nullptr;
        if (fopen_s(&f, g_propsIniPath, "rb") != 0 || !f)
            return false;

        char line[512];
        int activeIdx = -1;
        char sec[64] = {};

        while (fgets(line, sizeof(line), f))
        {
            char* s = line;
            while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
            if (*s == '\0' || *s == ';' || *s == '#') continue;

            if (*s == '[')
            {
                char* end = strchr(s + 1, ']');
                if (end)
                {
                    *end = '\0';
                    snprintf(sec, sizeof(sec), "%s", s + 1);
                    if (_strnicmp(sec, "Prop", 4) == 0 && sec[4] >= '0' && sec[4] <= '9')
                    {
                        g_entries.emplace_back();
                        activeIdx = static_cast<int>(g_entries.size()) - 1;
                    }
                    else
                    {
                        activeIdx = -1;
                    }
                }
                continue;
            }

            if (activeIdx < 0)
                continue;

            char* eq = strchr(s, '=');
            if (!eq)
                continue;
            *eq = '\0';
            char* kEnd = eq - 1;
            while (kEnd >= s && (*kEnd == ' ' || *kEnd == '\t')) *kEnd-- = '\0';

            char* v = eq + 1;
            while (*v == ' ' || *v == '\t') ++v;
            char* vEnd = v + strlen(v) - 1;
            while (vEnd >= v && (*vEnd == '\r' || *vEnd == '\n' || *vEnd == ' ' || *vEnd == '\t')) *vEnd-- = '\0';

            WorldPropEntry& e = g_entries[activeIdx];
            if (_stricmp(s, "Type") == 0)
            {
                e.type = ParsePropType(v);
                e.winterOnly = kPropDefs[static_cast<int>(e.type)].defaultWinterOnly;
            }
            else if (_stricmp(s, "X") == 0)         e.x = static_cast<float>(atof(v));
            else if (_stricmp(s, "Y") == 0)         e.y = static_cast<float>(atof(v));
            else if (_stricmp(s, "Z") == 0)         e.z = static_cast<float>(atof(v));
            else if (_stricmp(s, "RotX") == 0)      e.rotX = static_cast<float>(atof(v));
            else if (_stricmp(s, "RotY") == 0)      e.rotY = static_cast<float>(atof(v));
            else if (_stricmp(s, "Heading") == 0)   e.headingDeg = static_cast<float>(atof(v));
            else if (_stricmp(s, "Scale") == 0)     e.scale = std::clamp(static_cast<float>(atof(v)), 0.25f, 6.00f);
            else if (_stricmp(s, "WinterOnly") == 0) e.winterOnly = (atoi(v) != 0);
            else if (_stricmp(s, "SnapGround") == 0) e.snapGroundOnLoad = (atoi(v) != 0);
        }

        fclose(f);
        if (g_log)
            g_log("[HDacc] Loaded %u world prop(s) from %s\n", static_cast<unsigned>(g_entries.size()), g_propsIniPath);
        return true;
    }

    bool SaveToIni()
    {
        FILE* f = nullptr;
        if (fopen_s(&f, g_propsIniPath, "wb") != 0 || !f)
            return false;

        fprintf(f, "; World Prop Placements for HDacc.asi (loaded at startup, 0 MB RAM until within 160m)\n");
        fprintf(f, "; Edited interactively in-game via /dev -> Save INI\n");
        fprintf(f, "; Valid Types: snowman | neontree | xmastree | xmastree2 | reindeer | dronetree | gingerbread | santasleigh | bell | chubbysanta | dronesnowman | woodentree\n\n");
        fprintf(f, "[WorldProps]\nCount=%u\n\n", static_cast<unsigned>(g_entries.size()));

        for (size_t i = 0; i < g_entries.size(); ++i)
        {
            const WorldPropEntry& e = g_entries[i];
            const int ti = std::clamp(static_cast<int>(e.type), 0, static_cast<int>(WorldPropType::Count) - 1);
            fprintf(f, "[Prop%u]\n", static_cast<unsigned>(i));
            fprintf(f, "Type=%s\n", kPropDefs[ti].key);
            fprintf(f, "X=%.4f\n", e.x);
            fprintf(f, "Y=%.4f\n", e.y);
            fprintf(f, "Z=%.4f\n", e.z);
            fprintf(f, "RotX=%.4f\n", e.rotX);
            fprintf(f, "RotY=%.4f\n", e.rotY);
            fprintf(f, "Heading=%.4f\n", e.headingDeg);
            fprintf(f, "Scale=%.4f\n", e.scale);
            fprintf(f, "WinterOnly=%d\n", e.winterOnly ? 1 : 0);
            fprintf(f, "SnapGround=%d\n\n", e.snapGroundOnLoad ? 1 : 0);
        }

        fclose(f);
        if (g_log)
            g_log("[HDacc] Saved %u world prop(s) to %s\n", static_cast<unsigned>(g_entries.size()), g_propsIniPath);
        return true;
    }

    bool GetPlayerPosSafe(float* ox, float* oy, float* oz, float* oHeadingDeg)
    {
        __try {
            const uint8_t* ped = *reinterpret_cast<const uint8_t* const*>(0x00B6F5F0);
            if (!ped || !IsLikelyUserPtr(ped))
                return false;
            const uint8_t* mat = *reinterpret_cast<const uint8_t* const*>(ped + 0x14);
            if (mat && IsLikelyUserPtr(mat))
            {
                if (ox) *ox = *reinterpret_cast<const float*>(mat + 0x30);
                if (oy) *oy = *reinterpret_cast<const float*>(mat + 0x34);
                if (oz) *oz = *reinterpret_cast<const float*>(mat + 0x38);
                if (oHeadingDeg)
                {
                    const float fx = *reinterpret_cast<const float*>(mat + 0x10);
                    const float fy = *reinterpret_cast<const float*>(mat + 0x14);
                    float deg = atan2f(-fx, fy) * 57.2957795f;
                    while (deg < 0.0f) deg += 360.0f;
                    while (deg >= 360.0f) deg -= 360.0f;
                    *oHeadingDeg = deg;
                }
                return true;
            }
            if (ox) *ox = *reinterpret_cast<const float*>(ped + 0x04);
            if (oy) *oy = *reinterpret_cast<const float*>(ped + 0x08);
            if (oz) *oz = *reinterpret_cast<const float*>(ped + 0x0C);
            if (oHeadingDeg) *oHeadingDeg = 0.0f;
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    int AddPropAtPlayer(WorldPropType type)
    {
        float px = 0.0f, py = 0.0f, pz = 0.0f, hdg = 0.0f;
        if (!GetPlayerPosSafe(&px, &py, &pz, &hdg))
            return -1;

        const float rad = hdg * 0.0174532925f;
        const float fx = -sinf(rad);
        const float fy = cosf(rad);

        WorldPropEntry e;
        e.type = type;
        e.x = px + fx * 2.2f;
        e.y = py + fy * 2.2f;
        e.z = FindGroundZSafe(e.x, e.y, pz) - 0.02f;
        float face = hdg + 180.0f;
        while (face >= 360.0f) face -= 360.0f;
        e.headingDeg = face;
        e.scale = 1.0f;
        e.winterOnly = kPropDefs[static_cast<int>(type)].defaultWinterOnly;
        e.snapGroundOnLoad = false;
        e.groundResolved = true;

        g_entries.push_back(e);
        return static_cast<int>(g_entries.size()) - 1;
    }

    int AttachStarsToLamps(bool allNearby, float radiusM, int* outLastIdx)
    {
        float px = 0.0f, py = 0.0f, pz = 0.0f;
        if (!GetPlayerPosSafe(&px, &py, &pz, nullptr))
            return 0;

        struct LampCand { float sx, sy, sz, hdg, distSq; };
        std::vector<LampCand> cands;
        const float maxDistSq = radiusM * radiusM;

        auto isTrafficArmModel = [](int16_t mid) -> bool {
            return mid == 1283 || mid == 1284 || mid == 1315 ||
                   mid == 1350 || mid == 1351 || mid == 3516 || mid == 3855;
        };

        auto scanPool = [&](uintptr_t poolPtrAddr, size_t stride) {
            __try {
                struct RawPool { uint8_t* objs; uint8_t* flags; int32_t size; };
                const RawPool* pool = *reinterpret_cast<const RawPool* const*>(poolPtrAddr);
                if (!pool || !IsLikelyUserPtr(pool) || !pool->objs || !pool->flags) return;
                if (!IsLikelyUserPtr(pool->objs) || !IsLikelyUserPtr(pool->flags)) return;
                if (pool->size <= 0 || pool->size > 50000) return;

                for (int32_t i = 0; i < pool->size; ++i)
                {
                    if ((pool->flags[i] & 0x80u) != 0) continue; // empty slot
                    const uint8_t* ent = pool->objs + static_cast<size_t>(i) * stride;
                    const int16_t mid = *reinterpret_cast<const int16_t*>(ent + 0x22);
                    if (!isTrafficArmModel(mid)) continue;

                    float lx = 0.0f, ly = 0.0f, lz = 0.0f;
                    float rx = 1.0f, ry = 0.0f, rz = 0.0f;
                    float fx = 0.0f, fy = 1.0f, fz = 0.0f;
                    float ux = 0.0f, uy = 0.0f, uz = 1.0f;
                    float hdgDeg = 0.0f;

                    const uint8_t* mat = *reinterpret_cast<const uint8_t* const*>(ent + 0x14);
                    if (mat && IsLikelyUserPtr(mat))
                    {
                        rx = *reinterpret_cast<const float*>(mat + 0x00);
                        ry = *reinterpret_cast<const float*>(mat + 0x04);
                        rz = *reinterpret_cast<const float*>(mat + 0x08);
                        fx = *reinterpret_cast<const float*>(mat + 0x10);
                        fy = *reinterpret_cast<const float*>(mat + 0x14);
                        fz = *reinterpret_cast<const float*>(mat + 0x18);
                        ux = *reinterpret_cast<const float*>(mat + 0x20);
                        uy = *reinterpret_cast<const float*>(mat + 0x24);
                        uz = *reinterpret_cast<const float*>(mat + 0x28);
                        lx = *reinterpret_cast<const float*>(mat + 0x30);
                        ly = *reinterpret_cast<const float*>(mat + 0x34);
                        lz = *reinterpret_cast<const float*>(mat + 0x38);
                        hdgDeg = atan2f(-fx, fy) * 57.2957795f;
                    }
                    else
                    {
                        lx = *reinterpret_cast<const float*>(ent + 0x04);
                        ly = *reinterpret_cast<const float*>(ent + 0x08);
                        lz = *reinterpret_cast<const float*>(ent + 0x0C);
                        const float hRad = *reinterpret_cast<const float*>(ent + 0x10);
                        rx = cosf(hRad); ry = sinf(hRad); rz = 0.0f;
                        fx = -sinf(hRad); fy = cosf(hRad); fz = 0.0f;
                        hdgDeg = hRad * 57.2957795f;
                    }
                    while (hdgDeg < 0.0f) hdgDeg += 360.0f;
                    while (hdgDeg >= 360.0f) hdgDeg -= 360.0f;

                    // Per-model exact crossbar arm offsets measured from GTA SA traffic light DFFs + user calibration
                    float armOff = 2.50f;
                    float fwdOff = 0.00f;
                    float zOff   = -0.02f;
                    if (mid == 3516)                     { armOff = 3.20f;  fwdOff = 0.164f; zOff = -0.195f; } // LV vgsstriptlights1 (calibrated from Prop63/64)
                    else if (mid == 1284)                { armOff = 3.20f;  fwdOff = 0.00f;  zOff = 0.03f; } // MTraffic2
                    else if (mid == 1283)                { armOff = 2.50f;  fwdOff = 0.00f;  zOff = -0.02f; } // LS MTraffic1
                    else if (mid == 1315)                { armOff = 0.00f;  fwdOff = 0.00f;  zOff = 0.50f; } // SF trafficlight1
                    else if (mid == 1350 || mid == 3855) { armOff = -1.20f; fwdOff = 0.00f;  zOff = 5.19f; } // CJ_TRAFFIC_LIGHT4 / GAY_TRAFFIC_LIGHT (calibrated from Prop69)
                    else if (mid == 1351)                { armOff = -1.00f; fwdOff = 0.00f;  zOff = 3.56f; } // CJ_TRAFFIC_LIGHT5

                    const float sx = lx + rx * armOff + fx * fwdOff + ux * zOff;
                    const float sy = ly + ry * armOff + fy * fwdOff + uy * zOff;
                    const float sz = lz + rz * armOff + fz * fwdOff + uz * zOff;

                    const float dx = sx - px, dy = sy - py, dz = sz - pz;
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    if (d2 > maxDistSq) continue;

                    // Skip if a HangingStars prop is already attached to this lamp
                    bool exists = false;
                    for (const auto& ex : g_entries)
                    {
                        if (ex.type != WorldPropType::HangingStars) continue;
                        const float exDx = ex.x - sx, exDy = ex.y - sy, exDz = ex.z - sz;
                        if (exDx * exDx + exDy * exDy + exDz * exDz < 6.0f * 6.0f)
                        {
                            exists = true;
                            break;
                        }
                    }
                    if (exists) continue;

                    // Skip duplicate lamp entry across dummy/object pools
                    for (const auto& c : cands)
                    {
                        const float cDx = c.sx - sx, cDy = c.sy - sy, cDz = c.sz - sz;
                        if (cDx * cDx + cDy * cDy + cDz * cDz < 4.0f * 4.0f)
                        {
                            exists = true;
                            break;
                        }
                    }
                    if (!exists)
                        cands.push_back({ sx, sy, sz, hdgDeg, d2 });
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        };

        scanPool(0x00B744A0, 0x38);  // CPools::ms_pDummyPool
        scanPool(0x00B7449C, 0x19C); // CPools::ms_pObjectPool
        scanPool(0x00B74498, 0x38);  // CPools::ms_pBuildingPool

        if (cands.empty())
            return 0;

        std::sort(cands.begin(), cands.end(), [](const LampCand& a, const LampCand& b) {
            return a.distSq < b.distSq;
        });

        const size_t limit = allNearby ? cands.size() : 1u;
        int added = 0;
        for (size_t i = 0; i < limit; ++i)
        {
            WorldPropEntry e;
            e.type = WorldPropType::HangingStars;
            e.x = cands[i].sx;
            e.y = cands[i].sy;
            e.z = cands[i].sz;
            e.rotX = 0.0f;
            e.rotY = 0.0f;
            e.headingDeg = cands[i].hdg;
            e.scale = 1.0f;
            e.winterOnly = true;
            e.snapGroundOnLoad = false;
            e.groundResolved = true;
            g_entries.push_back(e);
            if (outLastIdx) *outLastIdx = static_cast<int>(g_entries.size()) - 1;
            ++added;
        }
        return added;
    }

    bool MovePropToPlayer(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(g_entries.size()))
            return false;
        float px = 0.0f, py = 0.0f, pz = 0.0f, hdg = 0.0f;
        if (!GetPlayerPosSafe(&px, &py, &pz, &hdg))
            return false;
        const float rad = hdg * 0.0174532925f;
        WorldPropEntry& e = g_entries[idx];
        e.x = px - sinf(rad) * 2.2f;
        e.y = py + cosf(rad) * 2.2f;
        e.z = FindGroundZSafe(e.x, e.y, pz) - 0.02f;
        float face = hdg + 180.0f;
        while (face >= 360.0f) face -= 360.0f;
        e.headingDeg = face;
        e.snapGroundOnLoad = false;
        e.groundResolved = true;
        return true;
    }

    bool SnapPropToGround(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(g_entries.size()))
            return false;
        WorldPropEntry& e = g_entries[idx];
        e.z = FindGroundZSafe(e.x, e.y, e.z) - 0.02f;
        e.snapGroundOnLoad = false;
        e.groundResolved = true;
        return true;
    }

    bool DeleteProp(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(g_entries.size()))
            return false;
        DestroyPropFx(g_entries[idx]);
        g_entries.erase(g_entries.begin() + idx);
        return true;
    }

    const std::vector<WorldPropEntry>& GetEntries()
    {
        return g_entries;
    }

    std::vector<WorldPropEntry>& GetMutableEntries()
    {
        return g_entries;
    }

    const char* GetTypeLabel(WorldPropType t)
    {
        const int ti = std::clamp(static_cast<int>(t), 0, static_cast<int>(WorldPropType::Count) - 1);
        return kPropDefs[ti].label;
    }

    void UnloadAllModels()
    {
        DestroyAllPropFx();
        for (int i = 0; i < static_cast<int>(WorldPropType::Count); ++i)
            UnloadModel(i);
        ReleaseGlowResources();
    }

    void RenderAll(bool devModeActive, int selectedPropIndex, bool enableSnowmen, bool enableXmasTree)
    {
        if (*reinterpret_cast<const uint8_t*>(0x00B7CB49) != 0)
            return;

        // Skip interiors (currArea != 0)
        if (*reinterpret_cast<const int32_t*>(0x00B72914) != 0)
        {
            DestroyAllPropFx();
            return;
        }

        if (g_entries.empty())
        {
            UnloadAllModels();
            return;
        }

        static bool s_summerCleaned = false;
        const bool winterOn = IsWinterActive();
        if (!winterOn && !devModeActive)
        {
            bool anyNonWinter = false;
            for (const auto& e : g_entries)
            {
                if (!e.winterOnly)
                {
                    anyNonWinter = true;
                    break;
                }
            }
            if (!anyNonWinter)
            {
                if (!s_summerCleaned)
                {
                    UnloadAllModels();
                    s_summerCleaned = true;
                }
                return;
            }
        }
        s_summerCleaned = false;

        float px = 0.0f, py = 0.0f, pz = 0.0f;
        if (!GetPlayerPosSafe(&px, &py, &pz, nullptr))
            return;

        bool needModel[static_cast<int>(WorldPropType::Count)] = {};

        for (size_t i = 0; i < g_entries.size(); ++i)
        {
            WorldPropEntry& e = g_entries[i];
            const int ti = static_cast<int>(e.type);
            if (ti < 0 || ti >= static_cast<int>(WorldPropType::Count))
                continue;

            const bool isSelected = devModeActive && (static_cast<int>(i) == selectedPropIndex);
            bool visible = true;
            if (!devModeActive)
            {
                if (e.type == WorldPropType::Snowman && !enableSnowmen)
                    visible = false;
                if (e.type == WorldPropType::XmasTree && !enableXmasTree)
                    visible = false;
            }
            if (e.winterOnly && !winterOn && !isSelected && !devModeActive)
                visible = false;

            const float dx = e.x - px;
            const float dy = e.y - py;
            const float dz = e.z - pz;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (!visible || distSq > 300.0f * 300.0f)
            {
                if (e.pFx) DestroyPropFx(e);
                continue;
            }
            needModel[ti] = true;
        }

        for (int ti = 0; ti < static_cast<int>(WorldPropType::Count); ++ti)
        {
            if (!needModel[ti])
                UnloadModel(ti);
        }

        bool anyNeeded = false;
        for (int ti = 0; ti < static_cast<int>(WorldPropType::Count); ++ti)
            anyNeeded |= needModel[ti];
        if (!anyNeeded)
            return;

        reinterpret_cast<void (__cdecl*)(void*)>(0x007354E0)(nullptr); // SetLightsWithTimeOfDayColour
        reinterpret_cast<void (__cdecl*)()>(0x00735C80)();             // ActivateDirectional
        reinterpret_cast<void (__cdecl*)()>(0x00735D30)();             // SetAmbientColours

        const RwV3dRaw xAxis = { 1.0f, 0.0f, 0.0f };
        const RwV3dRaw yAxis = { 0.0f, 1.0f, 0.0f };
        const RwV3dRaw zAxis = { 0.0f, 0.0f, 1.0f };

        IDirect3DDevice9* pDev = *reinterpret_cast<IDirect3DDevice9**>(0x00C97C28);
        g_glowBatch.clear();
        D3DMATRIX matView = {};
        float camRightX = 1.0f, camRightY = 0.0f, camRightZ = 0.0f;
        float camUpX    = 0.0f, camUpY    = 0.0f, camUpZ    = 1.0f;
        float toCamX    = 0.0f, toCamY    = -1.0f, toCamZ   = 0.0f;
        const bool hasCamView = (pDev && IsLikelyUserPtr(pDev) && SUCCEEDED(pDev->GetTransform(D3DTS_VIEW, &matView)));
        if (hasCamView)
        {
            camRightX = matView._11; camRightY = matView._21; camRightZ = matView._31;
            camUpX    = matView._12; camUpY    = matView._22; camUpZ    = matView._32;
            toCamX    = -matView._13; toCamY   = -matView._23; toCamZ   = -matView._33;
        }
        const float timeSec = static_cast<float>(GetTickCount()) * 0.001f;
        int heroCoronaCount = 0;

        for (size_t i = 0; i < g_entries.size(); ++i)
        {
            WorldPropEntry& e = g_entries[i];
            const int ti = static_cast<int>(e.type);
            if (ti < 0 || ti >= static_cast<int>(WorldPropType::Count) || !needModel[ti])
                continue;

            const bool isSelected = devModeActive && (static_cast<int>(i) == selectedPropIndex);
            if (!devModeActive)
            {
                if (e.type == WorldPropType::Snowman && !enableSnowmen)
                    continue;
                if (e.type == WorldPropType::XmasTree && !enableXmasTree)
                    continue;
            }
            if (e.winterOnly && !winterOn && !isSelected && !devModeActive)
                continue;

            const float dx = e.x - px;
            const float dy = e.y - py;
            const float dz = e.z - pz;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq > 260.0f * 260.0f)
                continue;

            // Camera frustum culling (generous bounding sphere so tall trees / hanging stars never pop at edges)
            if (hasCamView && !isSelected && !devModeActive)
            {
                const float vx = e.x * matView._11 + e.y * matView._21 + e.z * matView._31 + matView._41;
                const float vy = e.x * matView._12 + e.y * matView._22 + e.z * matView._32 + matView._42;
                const float vz = e.x * matView._13 + e.y * matView._23 + e.z * matView._33 + matView._43;
                const float boundR = 12.0f * (e.scale > 1.0f ? e.scale : 1.0f);
                if (vz < -boundR)
                    continue;
                if (vz > 0.0f && (fabsf(vx) > vz * 1.45f + boundR || fabsf(vy) > vz * 1.15f + boundR))
                    continue;
            }

            if (!EnsureModelLoaded(ti))
                continue;

            LoadedPropModel& mdl = g_models[ti];
            void* clump = mdl.pClump;
            void* frame = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(clump) + 0x04);
            if (!frame || !IsLikelyUserPtr(frame))
                continue;

            if (e.snapGroundOnLoad && !e.groundResolved)
            {
                e.z = FindGroundZSafe(e.x, e.y, e.z) - 0.02f;
                e.groundResolved = true;
            }

            const float s = std::clamp(e.scale, 0.25f, 6.00f);
            const RwV3dRaw scVec  = { s, s, s };
            const RwV3dRaw posVec = { e.x, e.y, e.z };

            reinterpret_cast<void* (__cdecl*)(void*, const RwV3dRaw*, int)>(0x007F0ED0)(frame, &scVec, 0 /*rwCOMBINEREPLACE*/);
            if (fabsf(e.rotX) > 0.01f)
                reinterpret_cast<void* (__cdecl*)(void*, const RwV3dRaw*, float, int)>(0x007F1010)(frame, &xAxis, e.rotX, 2 /*rwCOMBINEPOSTCONCAT*/);
            if (fabsf(e.rotY) > 0.01f)
                reinterpret_cast<void* (__cdecl*)(void*, const RwV3dRaw*, float, int)>(0x007F1010)(frame, &yAxis, e.rotY, 2 /*rwCOMBINEPOSTCONCAT*/);
            reinterpret_cast<void* (__cdecl*)(void*, const RwV3dRaw*, float, int)>(0x007F1010)(frame, &zAxis, e.headingDeg, 2 /*rwCOMBINEPOSTCONCAT*/);
            reinterpret_cast<void* (__cdecl*)(void*, const RwV3dRaw*, int)>(0x007F0E30)(frame, &posVec, 2 /*rwCOMBINEPOSTCONCAT*/);
            reinterpret_cast<void* (__cdecl*)(void*)>(0x007F0910)(frame);
            float dirNightScale = 1.0f;
            if (e.type == WorldPropType::Snowman)
            {
                const uint8_t gameHour = *reinterpret_cast<const uint8_t*>(0x00B70153);
                uint8_t val = 255;
                if (gameHour >= 21 || gameHour <= 4)      { val = 132; dirNightScale = 0.62f; }
                else if (gameHour == 20 || gameHour == 5) { val = 155; dirNightScale = 0.72f; }
                else if (gameHour == 19 || gameHour == 6) { val = 195; dirNightScale = 0.84f; }
                else                                      { val = 255; dirNightScale = 1.00f; }

                const uint32_t tr = (val == 255) ? 255u : static_cast<uint32_t>(val * 92 / 100);
                const uint32_t tg = (val == 255) ? 255u : static_cast<uint32_t>(val * 96 / 100);
                const uint32_t tb = static_cast<uint32_t>(val);
                const uint32_t rgba = (0xFFu << 24) | (tb << 16) | (tg << 8) | tr;
                if (rgba != g_lastSnowmanTint)
                {
                    g_lastSnowmanTint = rgba;
                    reinterpret_cast<void* (__cdecl*)(void*, void* (__cdecl*)(void*, void*), void*)>(0x00749B70)(
                        clump, &PropApplyAtomicTintCB, reinterpret_cast<void*>(static_cast<uintptr_t>(rgba)));
                }
                if (dirNightScale < 0.99f)
                    reinterpret_cast<void (__cdecl*)(float)>(0x00735A20)(dirNightScale); // SetAmbientAndDirectionalColours
            }

            DWORD prevAT = 0, prevAR = 0, prevAF = 0, prevAB = 0;
            if (kPropDefs[ti].keepAlpha && pDev && IsLikelyUserPtr(pDev))
            {
                pDev->GetRenderState(D3DRS_ALPHATESTENABLE, &prevAT);
                pDev->GetRenderState(D3DRS_ALPHAREF, &prevAR);
                pDev->GetRenderState(D3DRS_ALPHAFUNC, &prevAF);
                pDev->GetRenderState(D3DRS_ALPHABLENDENABLE, &prevAB);
                pDev->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
                pDev->SetRenderState(D3DRS_ALPHAREF, 95);
                pDev->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
                pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            }
            reinterpret_cast<void* (__cdecl*)(void*)>(0x00749B20)(clump);
            if (dirNightScale < 0.99f)
                reinterpret_cast<void (__cdecl*)()>(0x00735C40)(); // ReSetAmbientAndDirectionalColours
            if (kPropDefs[ti].keepAlpha && pDev && IsLikelyUserPtr(pDev))
            {
                pDev->SetRenderState(D3DRS_ALPHATESTENABLE, prevAT);
                pDev->SetRenderState(D3DRS_ALPHAREF, prevAR);
                pDev->SetRenderState(D3DRS_ALPHAFUNC, prevAF);
                pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, prevAB);
            }

            if (e.type == WorldPropType::Canale)
            {
                if (distSq <= 110.0f * 110.0f)
                {
                    const RwMatrixRaw* wm = reinterpret_cast<const RwMatrixRaw*>(reinterpret_cast<const uint8_t*>(frame) + 0x10);
                    const float lx = -0.013f, ly = -0.014f, lz = 0.055f;
                    const RwV3dRaw fxPos = {
                        lx * wm->right.x + ly * wm->up.x + lz * wm->at.x + wm->pos.x,
                        lx * wm->right.y + ly * wm->up.y + lz * wm->at.y + wm->pos.y,
                        lx * wm->right.z + ly * wm->up.z + lz * wm->at.z + wm->pos.z
                    };
                    EnsureCanaleFx(e, fxPos);
                }
                else if (e.pFx)
                {
                    DestroyPropFx(e);
                }
            }

            // Collect additive glow halos & hero coronas for glowing props
            if (hasCamView && !mdl.glowPoints.empty() && distSq <= 220.0f * 220.0f)
            {
                const RwMatrixRaw* wm = reinterpret_cast<const RwMatrixRaw*>(reinterpret_cast<const uint8_t*>(frame) + 0x10);
                const bool isColorGlobes = (e.type == WorldPropType::ColorGlobes);
                const bool isCompactGlow = (e.type == WorldPropType::Garland || e.type == WorldPropType::VineLights);
                const uint8_t gameHour = *reinterpret_cast<const uint8_t*>(0x00B70153);
                const bool isNight = (gameHour >= 19 || gameHour < 7);
                const float pushFwd = (isColorGlobes ? 0.16f : (isCompactGlow ? 0.085f : 0.11f)) * s;
                const float dayGlowMul = (isCompactGlow && !isNight) ? 0.35f : 1.0f;
                const float fade = (distSq > 165.0f * 165.0f) ? (1.0f - (sqrtf(distSq) - 165.0f) / 55.0f) : 1.0f;

                if (g_pAddPointLight && distSq <= 65.0f * 65.0f && (!isCompactGlow || isNight))
                {
                    const RwV3dRaw ptPos = { e.x, e.y, e.z + ((isCompactGlow || isColorGlobes) ? 0.45f : 1.5f) * s };
                    const RwV3dRaw ptDir = { 0.0f, 0.0f, 0.0f };
                    const float ptRad = (isColorGlobes ? 12.0f : (isCompactGlow ? 6.0f : 14.0f)) * s;
                    const float ptMul = isColorGlobes ? 0.55f : (isCompactGlow ? 0.38f : 0.70f);
                    g_pAddPointLight(0, ptPos, ptDir, ptRad,
                                     (mdl.avgR / 255.0f) * ptMul, (mdl.avgG / 255.0f) * ptMul, (mdl.avgB / 255.0f) * ptMul,
                                     0, false, nullptr);
                }

                static const uint8_t kOrbPalette[6][3] = {
                    { 255,  32,  48 }, // Deep Ruby Red
                    { 255, 185,  24 }, // Warm Gold
                    {  24, 235,  88 }, // Vivid Emerald
                    {  24, 190, 255 }, // Bright Cyan
                    {  55, 105, 255 }, // Royal Blue
                    { 195,  55, 255 }  // Festive Violet
                };

                for (size_t gi = 0; gi < mdl.glowPoints.size(); ++gi)
                {
                    if (g_glowBatch.size() >= 30000) break;
                    const PropGlowPoint& pt = mdl.glowPoints[gi];
                    const float wx = pt.lx * wm->right.x + pt.ly * wm->up.x + pt.lz * wm->at.x + wm->pos.x;
                    const float wy = pt.lx * wm->right.y + pt.ly * wm->up.y + pt.lz * wm->at.y + wm->pos.y;
                    const float wz = pt.lx * wm->right.z + pt.ly * wm->up.z + pt.lz * wm->at.z + wm->pos.z;

                    uint8_t curR = pt.r, curG = pt.g, curB = pt.b;
                    float twinkleMul = 1.0f;
                    if (isColorGlobes)
                    {
                        // Fast realistic LED snap ON/OFF (~40ms) + fresh vivid color each flash
                        const float cyclePos = timeSec * 1.35f + static_cast<float>(gi) * 0.28f + static_cast<float>(i) * 0.61f;
                        const int cycleIdx = static_cast<int>(floorf(cyclePos));
                        const float frac = cyclePos - static_cast<float>(cycleIdx);
                        if (frac < 0.36f || frac > 0.96f)
                            twinkleMul = 0.0f;
                        else if (frac < 0.40f)
                            twinkleMul = (frac - 0.36f) / 0.04f;
                        else if (frac > 0.92f)
                            twinkleMul = (0.96f - frac) / 0.04f;
                        else
                            twinkleMul = 1.0f;
                        if (twinkleMul <= 0.01f) continue;

                        const int palIdx = (cycleIdx + static_cast<int>(gi)) % 6;
                        const int pSafe = (palIdx < 0) ? (palIdx + 6) : palIdx;
                        curR = kOrbPalette[pSafe][0];
                        curG = kOrbPalette[pSafe][1];
                        curB = kOrbPalette[pSafe][2];
                    }

                    if (pt.isHero && g_pRegisterCorona && heroCoronaCount < 48 && distSq <= 200.0f * 200.0f)
                    {
                        const RwV3dRaw cPos = { wx, wy, wz };
                        const uint32_t cid = 0x7D4C0000u ^ static_cast<uint32_t>(i * 257u + gi);
                        const uint8_t cAlpha = isColorGlobes
                            ? static_cast<uint8_t>(std::clamp(245.0f * twinkleMul, 0.0f, 255.0f))
                            : ((isCompactGlow && !isNight) ? 95 : 220);
                        const float cRad = pt.radius * s * (isColorGlobes ? (1.45f * twinkleMul) : (isCompactGlow ? 1.15f : 1.4f));
                        g_pRegisterCorona(cid, nullptr, curR, curG, curB, cAlpha, cPos,
                                          cRad, 220.0f, 0, 0, false, false, 0, 0.0f, false, 0.5f, 0, 15.0f, false, false);
                        ++heroCoronaCount;
                    }

                    const float pulse = isColorGlobes ? twinkleMul : (0.84f + 0.16f * sinf(timeSec * 3.1f + pt.phase + static_cast<float>(i)));
                    const float rad = pt.radius * s * (isColorGlobes ? 0.96f : (0.94f + 0.06f * pulse));
                    const uint32_t a = static_cast<uint32_t>(std::clamp(pt.alpha * pulse * fade * dayGlowMul, 0.0f, 255.0f));
                    const D3DCOLOR col = (a << 24) | (static_cast<uint32_t>(curR) << 16) |
                                         (static_cast<uint32_t>(curG) << 8) | static_cast<uint32_t>(curB);

                    const float cx = wx + toCamX * pushFwd;
                    const float cy = wy + toCamY * pushFwd;
                    const float cz = wz + toCamZ * pushFwd;
                    const float rx = camRightX * rad, ry = camRightY * rad, rz = camRightZ * rad;
                    const float ux = camUpX    * rad, uy = camUpY    * rad, uz = camUpZ    * rad;

                    const GlowVertex vTL = { cx - rx + ux, cy - ry + uy, cz - rz + uz, col, 0.0f, 0.0f };
                    const GlowVertex vTR = { cx + rx + ux, cy + ry + uy, cz + rz + uz, col, 1.0f, 0.0f };
                    const GlowVertex vBL = { cx - rx - ux, cy - ry - uy, cz - rz - uz, col, 0.0f, 1.0f };
                    const GlowVertex vBR = { cx + rx - ux, cy + ry - uy, cz + rz - uz, col, 1.0f, 1.0f };
                    g_glowBatch.push_back(vTL); g_glowBatch.push_back(vTR); g_glowBatch.push_back(vBR);
                    g_glowBatch.push_back(vTL); g_glowBatch.push_back(vBR); g_glowBatch.push_back(vBL);

                    // Second pure additive bloom aura (identical engine feel to Reindeer / HangingStars)
                    if (isColorGlobes && g_glowBatch.size() + 6 <= 30000)
                    {
                        const float oRad = 0.54f * s;
                        const uint32_t oA = static_cast<uint32_t>(std::clamp(135.0f * twinkleMul * fade * (isNight ? 1.0f : 0.60f), 0.0f, 255.0f));
                        const D3DCOLOR oCol = (oA << 24) | (static_cast<uint32_t>(curR) << 16) |
                                              (static_cast<uint32_t>(curG) << 8) | static_cast<uint32_t>(curB);
                        const float orx = camRightX * oRad, ory = camRightY * oRad, orz = camRightZ * oRad;
                        const float oux = camUpX    * oRad, ouy = camUpY    * oRad, ouz = camUpZ    * oRad;
                        const GlowVertex oTL = { cx - orx + oux, cy - ory + ouy, cz - orz + ouz, oCol, 0.0f, 0.0f };
                        const GlowVertex oTR = { cx + orx + oux, cy + ory + ouy, cz + orz + ouz, oCol, 1.0f, 0.0f };
                        const GlowVertex oBL = { cx - orx - oux, cy - ory - ouy, cz - orz - ouz, oCol, 0.0f, 1.0f };
                        const GlowVertex oBR = { cx + orx - oux, cy + ory - ouy, cz + orz - ouz, oCol, 1.0f, 1.0f };
                        g_glowBatch.push_back(oTL); g_glowBatch.push_back(oTR); g_glowBatch.push_back(oBR);
                        g_glowBatch.push_back(oTL); g_glowBatch.push_back(oBR); g_glowBatch.push_back(oBL);
                    }
                }
            }
        }

        HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        const bool deviceOk = (pDev && IsLikelyUserPtr(pDev) && !(hGameWnd && IsIconic(hGameWnd)) && pDev->TestCooperativeLevel() == D3D_OK);
        if (!g_glowBatch.empty() && hasCamView && deviceOk && EnsureGlowResources(pDev))
        {
            if (s_pGlowSB) s_pGlowSB->Capture();

            const D3DMATRIX identity = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f
            };
            pDev->SetTransform(D3DTS_WORLD, &identity);
            pDev->SetVertexShader(nullptr);
            pDev->SetPixelShader(nullptr);
            pDev->SetRenderState(D3DRS_ZENABLE, TRUE);
            pDev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            pDev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            pDev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            pDev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            pDev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            pDev->SetRenderState(D3DRS_LIGHTING, FALSE);
            pDev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            pDev->SetRenderState(D3DRS_FOGENABLE, FALSE);

            pDev->SetTexture(0, s_pGlowTex);
            pDev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            pDev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            pDev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            pDev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            pDev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            pDev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            pDev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            pDev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            pDev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            pDev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            pDev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            pDev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

            pDev->SetFVF(kGlowFVF);
            pDev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(g_glowBatch.size() / 3),
                                  g_glowBatch.data(), sizeof(GlowVertex));

            if (s_pGlowSB) s_pGlowSB->Apply();
            *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
            *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
            *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        }
    }
}
