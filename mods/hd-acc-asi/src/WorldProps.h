#pragma once

#include <d3d9.h>
#include <cstdint>
#include <vector>

enum class WorldPropType : int
{
    Snowman      = 0,
    NeonTree     = 1,
    XmasTree     = 2,
    XmasTree2    = 3,
    Reindeer     = 4,
    DroneTree    = 5,
    Gingerbread  = 6,
    SantaSleigh  = 7,
    Bell         = 8,
    ChubbySanta  = 9,
    DroneSnowman = 10,
    WoodenTree   = 11,
    FairyLights  = 12,
    SquareLamps  = 13,
    BuntingFlags = 14,
    HangingStars = 15,
    PineWreath   = 16,
    IcicleLights = 17,
    Canale       = 18,
    PSLights     = 19,
    Garland      = 20,
    VineLights   = 21,
    ColorGlobes  = 22,
    Count        = 23
};

struct WorldPropEntry
{
    WorldPropType type            = WorldPropType::Snowman;
    float         x               = 0.0f;
    float         y               = 0.0f;
    float         z               = 0.0f;
    float         rotX            = 0.0f;
    float         rotY            = 0.0f;
    float         headingDeg      = 0.0f;
    float         scale           = 1.0f;
    bool          winterOnly      = true;
    bool          snapGroundOnLoad = false;
    bool          groundResolved  = false;
    void*         pFx             = nullptr;
};

namespace WorldProps
{
    using ResolveAssetFn = bool (*)(const char* relPath, char* outPath, size_t cap);
    using LoadManagedTexFn = IDirect3DTexture9* (*)(IDirect3DDevice9* pDev, const char* filePath, uint32_t* outW, uint32_t* outH, bool keepAlpha);
    using LogFn = void (*)(const char* fmt, ...);

    void Initialize(const char* moduleDir, const char* gameRoot,
                    ResolveAssetFn resolveFn, LoadManagedTexFn loadTexFn, LogFn logFn);

    bool LoadFromIni();
    bool SaveToIni();
    const char* GetIniPath();

    void RenderAll(bool devModeActive, int selectedPropIndex, bool enableSnowmen, bool enableXmasTree);
    void UnloadAllModels();

    const std::vector<WorldPropEntry>& GetEntries();
    std::vector<WorldPropEntry>& GetMutableEntries();

    int  AddPropAtPlayer(WorldPropType type);
    int  AttachStarsToLamps(bool allNearby, float radiusM, int* outLastIdx = nullptr);
    bool MovePropToPlayer(int idx);
    bool SnapPropToGround(int idx);
    bool DeleteProp(int idx);
    bool GetPlayerPosSafe(float* ox, float* oy, float* oz, float* oHeadingDeg);

    const char* GetTypeLabel(WorldPropType t);
    bool IsWinterActive();
}
