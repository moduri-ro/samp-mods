/*****************************************************************************
 *
 *  PROJECT:     DefinitiveMinimap
 *  FILE:        src/util/Utils.cpp
 *  PURPOSE:     Shared UI helpers and RenderWare cache invalidation
 *
 *****************************************************************************/

#include "pch.h"
#include "Utils.h"
#include "plugin.h"
#include "RenderWare.h"

void Ui::PoisonRwShaderCache()
{
    // 0xFFFFFFFF never equals a real shader; nullptr matches FFP and skips SetPixelShader.
    *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
}

HWND Ui::GameWindow()
{
    if (RsGlobal.ps && RsGlobal.ps->window)
        return RsGlobal.ps->window;
    return nullptr;
}

bool Ui::IsGameWindowFocused()
{
    HWND hwnd = GameWindow();
    if (!hwnd)
        return true;
    return GetForegroundWindow() == hwnd;
}

bool Ui::GetBackbufferSize(float& outW, float& outH)
{
    auto* dev = static_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!dev)
        return false;

    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb)
        return false;

    D3DSURFACE_DESC desc{};
    bb->GetDesc(&desc);
    bb->Release();
    if (desc.Width < 64 || desc.Height < 64)
        return false;

    outW = static_cast<float>(desc.Width);
    outH = static_cast<float>(desc.Height);
    return true;
}

void Ui::GetScreenSizeGame(float& outW, float& outH)
{
    outW = SCREEN_WIDTH;
    outH = SCREEN_HEIGHT;
}

void Ui::GetScreenSizeViewport(LPDIRECT3DDEVICE9 device, float& outW, float& outH)
{
    if (GetBackbufferSize(outW, outH))
        return;

    outW = SCREEN_WIDTH;
    outH = SCREEN_HEIGHT;

    D3DVIEWPORT9 vp{};
    if (!device || FAILED(device->GetViewport(&vp)) || vp.Width < 64 || vp.Height < 64)
        return;

    outW = static_cast<float>(vp.Width);
    outH = static_cast<float>(vp.Height);
}
