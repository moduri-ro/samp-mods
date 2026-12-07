#pragma once
#include <vector>
#include "CVector.h"

class GpsPath
{
public:
    static void InstallPatches();
    static bool GetActiveDestination(CVector& outDest);
    static bool BuildRoute(const CVector& destPos, std::vector<CVector>& outRoute, float* outDistance = nullptr);
    static float GetLastRouteDistance();
};
