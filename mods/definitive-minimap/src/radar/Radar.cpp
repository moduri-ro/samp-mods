/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/radar/Radar.cpp
 *  PURPOSE:     HUD radar facade - wraps RadarRenderer, host owns lifecycle
 *
 *****************************************************************************/

#include "pch.h"
#include "Radar.h"
#include "RadarRenderer.h"
#include "Config.h"

Radar::Radar()
    : m_pDevice(nullptr)
    , m_pRenderer(nullptr)
    , m_bInitialized(false)
{
}

Radar::~Radar()
{
    Shutdown();
}

bool Radar::Initialize(LPDIRECT3DDEVICE9 pDevice)
{
    if (m_bInitialized)
        return true;

    if (!pDevice)
        return false;

    m_pRenderer = new RadarRenderer();
    if (!m_pRenderer->Initialize(pDevice))
    {
        delete m_pRenderer;
        m_pRenderer = nullptr;
        return false;
    }

    const bool shapeCircle = RadarConfig::GetShapeCircle();
    m_pRenderer->SetRadarShapeCircle(shapeCircle);
    m_pRenderer->SetBorderShapeCircle(shapeCircle);
    m_pRenderer->SetShowGangZones(RadarConfig::GetShowGangZones());

    m_pDevice = pDevice;
    m_bInitialized = true;
    return true;
}

void Radar::Shutdown()
{
    if (m_pRenderer)
    {
        m_pRenderer->Shutdown();
        delete m_pRenderer;
        m_pRenderer = nullptr;
    }
    m_pDevice = nullptr;
    m_bInitialized = false;
}

void Radar::Render()
{
    if (!m_bInitialized || !m_pRenderer)
        return;

    const bool shapeCircle = RadarConfig::GetShapeCircle();
    m_pRenderer->SetRadarShapeCircle(shapeCircle);
    m_pRenderer->SetBorderShapeCircle(shapeCircle);
    m_pRenderer->SetShowGangZones(RadarConfig::GetShowGangZones());

    m_pRenderer->Render();
}

MapChunkManager* Radar::GetMapChunkManager() const
{
    return m_pRenderer ? m_pRenderer->GetMapChunkManager() : nullptr;
}
