/*****************************************************************************
 *
 *  PROJECT:     The-Definitive-UI
 *  FILE:        source/Radar/render/GpsRender.cpp
 *  PURPOSE:     GPS route rendering on the radar plane
 *
 *****************************************************************************/

#include "GpsRender.h"
#include "RadarGeometry.h"
#include "DxDrawPrimitives.h"
#include "Config.h"
#include "ColorUtils.h"
#include "plugin.h"
#include "common.h"
#include "RenderWare.h"
#include "CPlayerPed.h"
#include "CVehicle.h"
#include "CMenuManager.h"
#include "CRadar.h"
#include "CPathFind.h"
#include "CNodeAddress.h"
#include "CPathNode.h"
#include "CCheckpoints.h"
#include "CEntryExit.h"
#include "CTheScripts.h"
#include <algorithm>
#include <array>

#define GPS_LINE_WIDTH       6.0f
#define GPS_LINE_COLOR_A     255
#define GPS_LINE_R           255
#define GPS_LINE_G           220
#define GPS_LINE_B           0
#define MAX_NODE_POINTS      5000

namespace
{
    std::array<char, 1024> g_pathNodesToStream{};
    std::array<int, 50000> g_pathNodes{};
    constexpr std::array<uintptr_t, 8> kPathPatchAddresses = {
        0x44DE3C, 0x450D03, 0x451782, 0x451904,
        0x451AC3, 0x451B33, 0x4518F8, 0x4519B0
    };
    std::array<unsigned int, kPathPatchAddresses.size()> g_stockPathPatchValues{};
    bool g_stockPathPatchValuesSaved = false;
    bool g_pathfindingPatched = false;

    bool BuildRenderRoute(std::vector<RoutePoint3D>& outRoute, DWORD lineColor)
    {
        outRoute.clear();
        if (!RadarConfig::GetGps())
            return false;

        CPed* player = FindPlayerPed(0);
        if (!player)
            return false;

        const bool inVehicle = (player->m_pVehicle && player->bInVehicle);
        const int vehicleClass = inVehicle ? player->m_pVehicle->m_nVehicleSubClass : -1;
        if (inVehicle && (vehicleClass == VEHICLE_PLANE || vehicleClass == VEHICLE_HELI))
            return false;

        const CVector playerPos = FindPlayerCoors(0);
        CVector destPos{};
        bool foundDest = false;

        // 1. Waypoint placed by player on the pause map has highest priority
        if (FrontEndMenuManager.m_nTargetBlipIndex)
        {
            const int blipArrId = CRadar::GetActualBlipArrayIndex(FrontEndMenuManager.m_nTargetBlipIndex);
            if (blipArrId >= 0 && blipArrId < static_cast<int>(MAX_RADAR_TRACES))
            {
                const tRadarTrace& trace = CRadar::ms_RadarTrace[blipArrId];
                if (trace.m_bInUse && trace.m_nBlipDisplay && trace.m_nRadarSprite == RADAR_SPRITE_WAYPOINT)
                {
                    destPos = trace.m_vecPos;
                    if (trace.m_pEntryExit)
                        trace.m_pEntryExit->GetPositionRelativeToOutsideWorld(destPos);
                    foundDest = true;
                }
            }
        }

        // 2. Active RED checkpoint (SA-MP checkpoint / /gps / race checkpoint)
        // Strictly restricted to SA-MP checkpoint ID 1005 (0x3ED) only.
        if (!foundDest)
        {
            CVector bestRedPos{};
            bool foundRed = false;
            float closestRedDistSq = 999999999.0f;

            auto isTraceRed = [](const tRadarTrace& trace) -> bool {
                // In SA-MP, SetPlayerCheckpoint and SetPlayerRaceCheckpoint explicitly assign color ID 1005 (0x3ED).
                // Do NOT match 0 or 5, as 0 is the default/white color for ordinary map icons and player markers.
                return (trace.m_nColour == 1005);
            };

            // Search radar traces for coordinate / contact point red blips
            if (CRadar::ms_RadarTrace)
            {
                for (unsigned int i = 0; i < MAX_RADAR_TRACES; ++i)
                {
                    const tRadarTrace& trace = CRadar::ms_RadarTrace[i];
                    if (!trace.m_bInUse)
                        continue;
                    if (trace.m_nBlipDisplay != BLIP_DISPLAY_BOTH
                        && trace.m_nBlipDisplay != BLIP_DISPLAY_BLIP_ONLY)
                        continue;

                    const unsigned char spriteId = trace.m_nRadarSprite;
                    if (spriteId != RADAR_SPRITE_NONE)
                        continue;

                    if (trace.m_nBlipType != BLIP_COORD)
                        continue;

                    if (!isTraceRed(trace))
                        continue;

                    CVector pos = trace.m_vecPos;
                    if (trace.m_pEntryExit)
                        trace.m_pEntryExit->GetPositionRelativeToOutsideWorld(pos);

                    const float dx = pos.x - playerPos.x;
                    const float dy = pos.y - playerPos.y;
                    const float distSq = dx * dx + dy * dy;

                    if (distSq < closestRedDistSq)
                    {
                        closestRedDistSq = distSq;
                        bestRedPos = pos;
                        foundRed = true;
                    }
                }
            }

            if (foundRed)
            {
                destPos = bestRedPos;
                foundDest = true;
            }
        }

        if (!foundDest)
            return false;

        const float toDestDist2DSq = (destPos.x - playerPos.x) * (destPos.x - playerPos.x)
                                   + (destPos.y - playerPos.y) * (destPos.y - playerPos.y);
        // If already within 5 meters of destination, don't generate GPS route
        if (toDestDist2DSq < 25.0f)
            return false;

        if (destPos.z == 0.0f)
            destPos.z = playerPos.z;

        short nodesCount = 0;
        float gpsDistance = 0.0f;
        static std::array<CNodeAddress, MAX_NODE_POINTS> resultNodes{};
        static std::vector<CVector> s_cachedNodeCoords{};
        static int s_cachedStartSeg = 0;
        static CVector s_lastSearchPlayer{};
        static CVector s_lastSearchDest{};
        static bool s_lastSearchBoat = false;
        static unsigned int s_lastSearchTime = 0;

        const bool isBoat = (vehicleClass == VEHICLE_BOAT);
        const unsigned int nowMs = CTimer::m_snTimeInMilliseconds;
        const float playerMovedSq = (playerPos.x - s_lastSearchPlayer.x) * (playerPos.x - s_lastSearchPlayer.x)
                                  + (playerPos.y - s_lastSearchPlayer.y) * (playerPos.y - s_lastSearchPlayer.y);
        const float destMovedSq   = (destPos.x - s_lastSearchDest.x) * (destPos.x - s_lastSearchDest.x)
                                  + (destPos.y - s_lastSearchDest.y) * (destPos.y - s_lastSearchDest.y);
        const bool emptyRetry    = (s_cachedNodeCoords.empty() && (nowMs - s_lastSearchTime >= 250u));
        const bool movingRefresh = (playerMovedSq > 4.0f && (nowMs - s_lastSearchTime >= 500u));
        const bool needSearch    = (s_lastSearchTime == 0)
                                || emptyRetry
                                || (isBoat != s_lastSearchBoat)
                                || (destMovedSq > 1.0f)
                                || (playerMovedSq > 225.0f)
                                || movingRefresh
                                || (nowMs - s_lastSearchTime >= 2000u);

        if (needSearch)
        {
            ThePaths.DoPathSearch(0, playerPos, CNodeAddress(), destPos,
                resultNodes.data(), &nodesCount, MAX_NODE_POINTS, &gpsDistance,
                999999.0f, nullptr, 999999.0f, false, CNodeAddress(), false,
                isBoat);
            s_cachedNodeCoords.clear();
            if (nodesCount > 0)
            {
                s_cachedNodeCoords.reserve(static_cast<size_t>(nodesCount));
                for (short i = 0; i < nodesCount; ++i)
                    s_cachedNodeCoords.push_back(ThePaths.GetPathNode(resultNodes[i])->GetNodeCoors());
            }
            s_cachedStartSeg   = 0;
            s_lastSearchPlayer = playerPos;
            s_lastSearchDest   = destPos;
            s_lastSearchBoat   = isBoat;
            s_lastSearchTime   = nowMs ? nowMs : 1u;
        }

        if (s_cachedNodeCoords.empty())
        {
            outRoute.push_back({ playerPos.x + RadarGeometry::RADAR_OFFSET_X, playerPos.y + RadarGeometry::RADAR_OFFSET_Y, RadarGeometry::RADAR_ROUTE_Z, lineColor });
            outRoute.push_back({ destPos.x + RadarGeometry::RADAR_OFFSET_X, destPos.y + RadarGeometry::RADAR_OFFSET_Y, RadarGeometry::RADAR_ROUTE_Z, lineColor });
            return true;
        }

        const int nodeCount = static_cast<int>(s_cachedNodeCoords.size());
        int scanBegin = 0;
        if (s_cachedStartSeg > 2 && s_cachedStartSeg < nodeCount)
        {
            const CVector& hint = s_cachedNodeCoords[s_cachedStartSeg];
            const float dxH = playerPos.x - hint.x;
            const float dyH = playerPos.y - hint.y;
            if (dxH * dxH + dyH * dyH < 22500.0f)
                scanBegin = s_cachedStartSeg - 2;
        }

        int startSegment = scanBegin;
        bool foundSegment = false;
        D3DXVECTOR3 adjustedStart(playerPos.x, playerPos.y, playerPos.z);
        const D3DXVECTOR3 playerPoint(playerPos.x, playerPos.y, playerPos.z);

        for (int i = scanBegin; i < nodeCount - 1; ++i)
        {
            const CVector& p0 = s_cachedNodeCoords[i];
            const CVector& p1 = s_cachedNodeCoords[i + 1];
            D3DXVECTOR3 segStart(p0.x, p0.y, p0.z);
            D3DXVECTOR3 segDir(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);
            const float segLength = D3DXVec3Length(&segDir);
            if (segLength < 0.01f)
                continue;
            D3DXVec3Normalize(&segDir, &segDir);

            const D3DXVECTOR3 toPlayer = playerPoint - segStart;
            const float projection = D3DXVec3Dot(&toPlayer, &segDir);
            if (projection >= segLength)
            {
                startSegment = i + 1;
                continue;
            }
            if (projection > 0.0f)
            {
                adjustedStart = segStart + segDir * projection;
                startSegment = i;
                foundSegment = true;
                break;
            }
            const D3DXVECTOR3 toSegment = segStart - playerPoint;
            if (D3DXVec3Length(&toSegment) < 50.0f)
            {
                adjustedStart = playerPoint;
                startSegment = i;
                foundSegment = true;
                break;
            }
        }
        s_cachedStartSeg = startSegment;

        outRoute.reserve(static_cast<size_t>(nodeCount) + 2);
        outRoute.push_back({ adjustedStart.x + RadarGeometry::RADAR_OFFSET_X, adjustedStart.y + RadarGeometry::RADAR_OFFSET_Y, RadarGeometry::RADAR_ROUTE_Z, lineColor });
        const int startIndex = foundSegment ? (startSegment + 1) : 0;
        for (int i = startIndex; i < nodeCount; ++i)
        {
            const CVector& pt = s_cachedNodeCoords[i];
            outRoute.push_back({ pt.x + RadarGeometry::RADAR_OFFSET_X, pt.y + RadarGeometry::RADAR_OFFSET_Y, RadarGeometry::RADAR_ROUTE_Z, lineColor });
        }
        outRoute.push_back({ destPos.x + RadarGeometry::RADAR_OFFSET_X, destPos.y + RadarGeometry::RADAR_OFFSET_Y, RadarGeometry::RADAR_ROUTE_Z, lineColor });
        return outRoute.size() >= 2;
    }
}

GpsRenderer::GpsRenderer(LPDIRECT3DDEVICE9 pDevice)
    : m_pDevice(pDevice)
    , m_bInitialized(false)
{
}

GpsRenderer::~GpsRenderer()
{
    Shutdown();
}

void GpsRenderer::SetPathfindingPatchesEnabled(bool enabled)
{
    if (!g_stockPathPatchValuesSaved)
    {
        for (size_t i = 0; i < kPathPatchAddresses.size(); ++i)
            g_stockPathPatchValues[i] = plugin::patch::GetUInt(kPathPatchAddresses[i]);
        g_stockPathPatchValuesSaved = true;
    }

    if (enabled)
    {
        if (g_pathfindingPatched)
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
        g_pathfindingPatched = true;
        return;
    }

    if (!g_pathfindingPatched)
        return;
    for (size_t i = 0; i < kPathPatchAddresses.size(); ++i)
        plugin::patch::SetUInt(kPathPatchAddresses[i], g_stockPathPatchValues[i]);
    g_pathfindingPatched = false;
}

bool GpsRenderer::Initialize()
{
    if (!m_pDevice)
        return false;
    m_bInitialized = true;
    return true;
}

void GpsRenderer::Shutdown()
{
    m_bInitialized = false;
}

void GpsRenderer::Render(DxDrawPrimitives* pDraw,
    float centerX, float centerY, float sizeX, float sizeY,
    const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
    float fov, float nearPlane, float farPlane,
    float rtWidth, float rtHeight, float projectionAspect,
    bool shapeCircle, float halfX, float halfY,
    float cullCenterX, float cullCenterY, float cullRadius)
{
    (void)centerX; (void)centerY; (void)sizeX; (void)sizeY;
    (void)shapeCircle; (void)halfX; (void)halfY;

    if (!m_bInitialized || !pDraw)
        return;

    const DWORD lineColor = RadarConfig::IsGta6Shape()
        ? tocolor(253, 117, 167, GPS_LINE_COLOR_A)
        : tocolor(GPS_LINE_R, GPS_LINE_G, GPS_LINE_B, GPS_LINE_COLOR_A);
    static std::vector<RoutePoint3D> route;
    if (!BuildRenderRoute(route, lineColor))
        return;

    float lineWidth = GPS_LINE_WIDTH * RadarGeometry::GetRadarScale();

    // Keep scissor restore even if the D3D route draw early-outs.
    struct ScissorGuard
    {
        IDirect3DDevice9* device = nullptr;
        DWORD oldEnable = 0;
        RECT oldRect{};
        bool active = false;

        ~ScissorGuard()
        {
            if (!active || !device)
                return;
            device->SetScissorRect(&oldRect);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE, oldEnable);
        }
    } scissor;

    const bool canScissor = (reinterpret_cast<D3DCAPS9 const*>(RwD3D9GetCaps())->RasterCaps & D3DPRASTERCAPS_SCISSORTEST) != 0;
    if (canScissor && m_pDevice)
    {
        scissor.device = m_pDevice;
        m_pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissor.oldEnable);
        m_pDevice->GetScissorRect(&scissor.oldRect);
        scissor.active = true;

        RECT rect;
        rect.left = static_cast<LONG>(centerX - sizeX * 0.5f + 2.0f);
        rect.top = static_cast<LONG>(centerY - sizeY * 0.5f + 2.0f);
        rect.right = static_cast<LONG>(centerX + sizeX * 0.5f - 2.0f);
        rect.bottom = static_cast<LONG>(centerY + sizeY * 0.5f - 2.0f);
        m_pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        m_pDevice->SetScissorRect(&rect);
    }

    pDraw->dxDrawRoute3D(route, cameraPos, cameraRot, fov, nearPlane, farPlane,
        projectionAspect, lineWidth, cullCenterX, cullCenterY, cullRadius);
}
