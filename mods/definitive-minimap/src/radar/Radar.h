/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/radar/Radar.h
 *  PURPOSE:     HUD radar facade — wraps RadarRenderer, host owns lifecycle
 *
 *****************************************************************************/

#pragma once

#include <d3d9.h>
#include "Config.h"

class RadarRenderer;
class MapChunkManager;

class Radar
{
public:
    struct Path
    {
        static constexpr const char* MapTxd      = "DefinitiveMinimap\\map.txd";
        static constexpr const char* BlipTxd     = "DefinitiveMinimap\\blip.txd";
        static constexpr const char* BlipLinePng = "DefinitiveMinimap\\blip\\line.png";
        static constexpr const char* BlipRingPng = "DefinitiveMinimap\\blip\\RingPlane.png";

        // Fallbacks
        static constexpr const char* FallbackMapTxd  = "The-Definitive-UI.SA\\map.txd";
        static constexpr const char* FallbackBlipTxd = "The-Definitive-UI.SA\\blip.txd";
    };

    Radar();
    ~Radar();

    bool Initialize(LPDIRECT3DDEVICE9 pDevice);
    void Shutdown();
    void Render();

    bool IsInitialized() const { return m_bInitialized; }
    MapChunkManager* GetMapChunkManager() const;

private:
    LPDIRECT3DDEVICE9 m_pDevice;
    RadarRenderer*    m_pRenderer;
    bool              m_bInitialized;
};
