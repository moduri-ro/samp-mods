#pragma once
#include <windows.h>
#include <d3d9.h>
#include <cstdint>

class EnhancedGrass
{
public:
    static void Initialize();
    static void Shutdown();
    static void Process();

    static void OnLostDevice();
    static void OnResetDevice();

    static int GetRenderedTuftCount();
    static int GetActiveBatchCount();
    static bool IsCustomTxdLoaded();
};
