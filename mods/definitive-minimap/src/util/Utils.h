/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/util/Utils.h
 *  PURPOSE:     Shared UI helpers and RenderWare cache invalidation
 *
 *****************************************************************************/

#pragma once

#include <d3d9.h>

struct UiRect
{
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    bool Contains(float x, float y) const
    {
        return x >= left && x < right && y >= top && y < bottom;
    }
};

namespace Ui
{
    constexpr float kRefW = 2560.0f;
    constexpr float kRefH = 1440.0f;

    inline float Sx(float screenW) { return screenW / kRefW; }
    inline float Sy(float screenH) { return screenH / kRefH; }

    HWND GameWindow();
    bool IsGameWindowFocused();

    bool GetBackbufferSize(float& outW, float& outH);
    void GetScreenSizeGame(float& outW, float& outH);
    void GetScreenSizeViewport(LPDIRECT3DDEVICE9 device, float& outW, float& outH);

    void PoisonRwShaderCache();
}
