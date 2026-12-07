#include "GpsPath.h"
#include "plugin.h"
#include "CPathFind.h"
#include "CRadar.h"
#include "CEntryExit.h"
#include "CMenuManager.h"
#include "CPlayerPed.h"
#include "CVehicle.h"
#include <array>

namespace
{
    std::array<char, 1024> g_pathNodesToStream{};
    std::array<int, 50000> g_pathNodes{};
    bool g_patchesInstalled = false;
    float g_lastRouteDistance = 0.0f;
}

float GpsPath::GetLastRouteDistance()
{
    return g_lastRouteDistance;
}

void GpsPath::InstallPatches()
{
    if (g_patchesInstalled)
        return;

    std::fill(g_pathNodesToStream.begin(), g_pathNodesToStream.end(), 1);
    std::fill(g_pathNodes.begin(), g_pathNodes.end(), -1);

    plugin::patch::SetPointer(0x44DE3C, g_pathNodesToStream.data());
    plugin::patch::SetPointer(0x450D03, g_pathNodesToStream.data());
    plugin::patch::SetPointer(0x451782, g_pathNodes.data());
    plugin::patch::SetPointer(0x451904, g_pathNodes.data());
    plugin::patch::SetPointer(0x451AC3, g_pathNodes.data());
    plugin::patch::SetPointer(0x451B33, g_pathNodes.data());
    plugin::patch::SetUInt(0x4518F8, 50000);
    plugin::patch::SetUInt(0x4519B0, 49950);

    g_patchesInstalled = true;
}

bool GpsPath::GetActiveDestination(CVector& outDest)
{
    // Priority 1: Manual waypoint placed on pause menu map
    if (FrontEndMenuManager.m_nTargetBlipIndex)
    {
        const int blipArrId = CRadar::GetActualBlipArrayIndex(FrontEndMenuManager.m_nTargetBlipIndex);
        if (blipArrId >= 0 && blipArrId < static_cast<int>(MAX_RADAR_TRACES))
        {
            const tRadarTrace& trace = CRadar::ms_RadarTrace[blipArrId];
            if (trace.m_bInUse && trace.m_nBlipDisplay && trace.m_nRadarSprite == RADAR_SPRITE_WAYPOINT)
            {
                outDest = trace.m_vecPos;
                if (trace.m_pEntryExit)
                    trace.m_pEntryExit->GetPositionRelativeToOutsideWorld(outDest);
                return true;
            }
        }
    }

    // Priority 2: SA-MP Checkpoint (color 1005 / 0x3ED)
    if (CRadar::ms_RadarTrace)
    {
        float closestDistSq = 999999999.0f;
        bool found = false;
        CVector bestPos{};
        const CVector playerPos = FindPlayerCoors(0);

        for (unsigned int i = 0; i < MAX_RADAR_TRACES; ++i)
        {
            const tRadarTrace& trace = CRadar::ms_RadarTrace[i];
            if (!trace.m_bInUse)
                continue;
            if (trace.m_nBlipDisplay != BLIP_DISPLAY_BOTH && trace.m_nBlipDisplay != BLIP_DISPLAY_BLIP_ONLY)
                continue;
            if (trace.m_nRadarSprite != RADAR_SPRITE_NONE)
                continue;
            if (trace.m_nBlipType != BLIP_COORD)
                continue;
            if (trace.m_nColour != 1005) // SA-MP checkpoint ID
                continue;

            CVector pos = trace.m_vecPos;
            if (trace.m_pEntryExit)
                trace.m_pEntryExit->GetPositionRelativeToOutsideWorld(pos);

            const float dx = pos.x - playerPos.x;
            const float dy = pos.y - playerPos.y;
            const float distSq = dx * dx + dy * dy;
            if (distSq < closestDistSq)
            {
                closestDistSq = distSq;
                bestPos = pos;
                found = true;
            }
        }

        if (found)
        {
            outDest = bestPos;
            return true;
        }
    }

    return false;
}

bool GpsPath::BuildRoute(const CVector& destPos, std::vector<CVector>& outRoute, float* outDistance)
{
    outRoute.clear();
    g_lastRouteDistance = 0.0f;
    if (outDistance)
        *outDistance = 0.0f;

    CPed* player = FindPlayerPed(0);
    if (!player)
        return false;

    const CVector playerPos = FindPlayerCoors(0);
    const float distSq = (destPos.x - playerPos.x) * (destPos.x - playerPos.x) +
                         (destPos.y - playerPos.y) * (destPos.y - playerPos.y);
    if (distSq < 25.0f) // Within 5m of destination
        return false;

    CVector searchDest = destPos;
    if (searchDest.z == 0.0f)
        searchDest.z = playerPos.z;

    short nodesCount = 0;
    float gpsDistance = 0.0f;
    static std::array<CNodeAddress, 256> resultNodes{};

    const bool inVehicle = (player->m_pVehicle && player->bInVehicle);
    const bool isBoat = inVehicle && (player->m_pVehicle->m_nVehicleSubClass == VEHICLE_BOAT);

    ThePaths.DoPathSearch(0, playerPos, CNodeAddress(), searchDest,
        resultNodes.data(), &nodesCount, 256, &gpsDistance,
        999999.0f, nullptr, 999999.0f, false, CNodeAddress(), false, isBoat);

    float calculatedDist = 0.0f;
    if (nodesCount <= 0)
    {
        outRoute.push_back(playerPos);
        outRoute.push_back(destPos);
        calculatedDist = sqrtf(distSq);
    }
    else
    {
        outRoute.reserve(static_cast<size_t>(nodesCount) + 2);
        outRoute.push_back(playerPos);
        for (short i = 0; i < nodesCount; ++i)
        {
            CPathNode* node = ThePaths.GetPathNode(resultNodes[i]);
            if (node)
                outRoute.push_back(node->GetNodeCoors());
        }
        outRoute.push_back(destPos);

        if (gpsDistance > 0.0f)
        {
            calculatedDist = gpsDistance;
        }
        else
        {
            for (size_t i = 1; i < outRoute.size(); ++i)
            {
                const float dx = outRoute[i].x - outRoute[i - 1].x;
                const float dy = outRoute[i].y - outRoute[i - 1].y;
                calculatedDist += sqrtf(dx * dx + dy * dy);
            }
        }
    }

    g_lastRouteDistance = calculatedDist;
    if (outDistance)
        *outDistance = calculatedDist;

    return outRoute.size() >= 2;
}
