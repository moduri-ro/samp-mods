#pragma once
#include <d3d9.h>
#include <d3dx9.h>

class MapOverlay
{
public:
    static void Initialize();
    static void OnLostDevice();
    static void Shutdown();
    static void Render();
    static bool IsActive();
    static void ReloadMapTexture();

private:
    static bool IsSampInputActive();
    static void EnsureTextures(IDirect3DDevice9* pDevice);
    static void WorldToScreen(float worldX, float worldY, float mapLeft, float mapTop, float mapSize, float& outScreenX, float& outScreenY);
    static void DrawThickLine(IDirect3DDevice9* pDevice, float x0, float y0, float x1, float y1, float width, DWORD color);
    static void DrawRotatedQuad(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTex, float cx, float cy, float w, float h, float angleRad, DWORD color);
    static void DrawTexturedQuad(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTex, float x, float y, float w, float h, DWORD color);
};
