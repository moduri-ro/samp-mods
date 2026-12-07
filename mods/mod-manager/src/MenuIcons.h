#pragma once
#include "DrawUtils.h"

namespace MenuIcons
{
    inline void DrawThickLine(IDirect3DDevice9* pDevice, float x1, float y1, float x2, float y2, float thickness, DWORD color)
    {
        DrawUtils::DrawThickLine(pDevice, x1, y1, x2, y2, thickness, color);
    }

    inline void DrawRectOutline(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
    {
        DrawUtils::DrawRectOutline(pDevice, x, y, w, h, thickness, color);
    }

    inline void DrawFilledBox(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
    {
        DrawUtils::DrawFilledBox(pDevice, x, y, w, h, color);
    }

    inline void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float r, float thickness, DWORD color, int segments = 16)
    {
        DrawUtils::DrawCircleOutline(pDevice, cx, cy, r, thickness, color, segments);
    }

    inline void DrawCircleFill(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color, int segments = 12)
    {
        DrawUtils::DrawCircleFill(pDevice, cx, cy, r, color, segments);
    }

    inline void DrawIconHUD(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.5f, cy - 6.0f, 15.0f, 12.0f, 1.5f, col);
        DrawFilledBox(pDevice, cx - 5.0f, cy - 3.5f, 3.5f, 3.5f, col);
        DrawThickLine(pDevice, cx, cy - 2.0f, cx + 5.0f, cy - 2.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 5.0f, cy + 2.5f, cx + 5.0f, cy + 2.5f, 1.5f, col);
    }

    inline void DrawIconGauge(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        const float r = 7.0f;
        const float pi = 3.14159265f;
        const int segs = 10;
        float prevX = cx + cosf(pi * 0.8f) * r;
        float prevY = cy + sinf(pi * 0.8f) * r;
        for (int i = 1; i <= segs; ++i)
        {
            float a = pi * 0.8f + (static_cast<float>(i) / segs) * (pi * 1.4f);
            float px = cx + cosf(a) * r;
            float py = cy + sinf(a) * r;
            DrawThickLine(pDevice, prevX, prevY, px, py, 1.5f, col);
            prevX = px;
            prevY = py;
        }
        DrawThickLine(pDevice, cx, cy + 1.0f, cx + 4.5f, cy - 3.5f, 1.6f, col);
    }

    inline void DrawIconMap(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawThickLine(pDevice, cx - 6.5f, cy - 4.0f, cx - 2.0f, cy - 6.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 2.0f, cy - 6.0f, cx + 2.0f, cy - 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx + 2.0f, cy - 4.0f, cx + 6.5f, cy - 6.0f, 1.5f, col);
        DrawThickLine(pDevice, cx + 6.5f, cy - 6.0f, cx + 6.5f, cy + 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx + 6.5f, cy + 4.0f, cx + 2.0f, cy + 6.0f, 1.5f, col);
        DrawThickLine(pDevice, cx + 2.0f, cy + 6.0f, cx - 2.0f, cy + 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 2.0f, cy + 4.0f, cx - 6.5f, cy + 6.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 6.5f, cy + 6.0f, cx - 6.5f, cy - 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 2.0f, cy - 6.0f, cx - 2.0f, cy + 4.0f, 1.2f, col);
        DrawThickLine(pDevice, cx + 2.0f, cy - 4.0f, cx + 2.0f, cy + 6.0f, 1.2f, col);
    }

    inline void DrawIconCrosshair(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 5.5f, 1.4f, col, 16);
        DrawThickLine(pDevice, cx - 8.5f, cy, cx - 3.5f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx + 3.5f, cy, cx + 8.5f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx, cy - 8.5f, cx, cy - 3.5f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy + 3.5f, cx, cy + 8.5f, 1.5f, col);
    }

    inline void DrawIconRadar(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 7.0f, 1.5f, col, 16);
        DrawCircleFill(pDevice, cx, cy, 2.0f, col, 10);
        DrawThickLine(pDevice, cx, cy, cx + 4.5f, cy - 4.5f, 1.5f, col);
    }

    inline void DrawIconDialogs(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.5f, cy - 5.5f, 15.0f, 11.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 7.5f, cy - 1.8f, cx + 7.5f, cy - 1.8f, 1.3f, col);
        DrawThickLine(pDevice, cx - 4.5f, cy + 1.5f, cx + 4.5f, cy + 1.5f, 1.3f, col);
    }

    inline void DrawIconGrass(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawThickLine(pDevice, cx - 7.0f, cy + 6.5f, cx + 7.0f, cy + 6.5f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy + 6.5f, cx + 0.5f, cy - 1.5f, 1.5f, col);
        DrawThickLine(pDevice, cx + 0.5f, cy - 1.5f, cx + 2.5f, cy - 7.0f, 1.3f, col);
        DrawThickLine(pDevice, cx - 2.0f, cy + 6.5f, cx - 4.0f, cy + 0.5f, 1.4f, col);
        DrawThickLine(pDevice, cx - 4.0f, cy + 0.5f, cx - 6.5f, cy - 4.5f, 1.2f, col);
        DrawThickLine(pDevice, cx + 2.0f, cy + 6.5f, cx + 4.5f, cy + 1.0f, 1.4f, col);
        DrawThickLine(pDevice, cx + 4.5f, cy + 1.0f, cx + 7.0f, cy - 3.5f, 1.2f, col);
    }

    inline void DrawIconFixes(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        // Sleek emergency light beacon & siren strobe icon
        DrawThickLine(pDevice, cx - 7.0f, cy + 5.5f, cx + 7.0f, cy + 5.5f, 1.5f, col);
        DrawRectOutline(pDevice, cx - 4.5f, cy - 2.0f, 9.0f, 6.5f, 1.3f, col);
        DrawCircleOutline(pDevice, cx, cy - 2.0f, 4.5f, 1.3f, col, 12);
        // Radiating strobe rays
        DrawThickLine(pDevice, cx - 6.5f, cy - 5.5f, cx - 4.0f, cy - 3.5f, 1.3f, col);
        DrawThickLine(pDevice, cx, cy - 7.5f, cx, cy - 4.5f, 1.3f, col);
        DrawThickLine(pDevice, cx + 6.5f, cy - 5.5f, cx + 4.0f, cy - 3.5f, 1.3f, col);
    }

    inline void DrawIconNeon(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawThickLine(pDevice, cx - 5.0f, cy - 4.0f, cx - 3.0f, cy - 6.5f, 1.3f, col);
        DrawThickLine(pDevice, cx - 3.0f, cy - 6.5f, cx + 3.0f, cy - 6.5f, 1.3f, col);
        DrawThickLine(pDevice, cx + 3.0f, cy - 6.5f, cx + 5.0f, cy - 4.0f, 1.3f, col);
        DrawRectOutline(pDevice, cx - 7.0f, cy - 4.0f, 14.0f, 4.8f, 1.3f, col);
        DrawThickLine(pDevice, cx - 6.5f, cy + 3.8f, cx + 6.5f, cy + 3.8f, 1.8f, col);
        DrawThickLine(pDevice, cx - 4.5f, cy + 6.5f, cx + 4.5f, cy + 6.5f, 1.2f, col);
    }

    inline void DrawIconBorderless(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.0f, cy - 6.0f, 14.0f, 9.5f, 1.4f, col);
        DrawFilledBox(pDevice, cx - 1.2f, cy + 3.5f, 2.4f, 2.2f, col);
        DrawFilledBox(pDevice, cx - 4.0f, cy + 5.7f, 8.0f, 1.3f, col);
    }

    inline void DrawIconModManager(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        // Stacked toggle sliders icon (3 horizontal tracks with indicator knobs)
        DrawThickLine(pDevice, cx - 7.0f, cy - 4.5f, cx + 7.0f, cy - 4.5f, 1.4f, col);
        DrawCircleFill(pDevice, cx + 2.5f, cy - 4.5f, 2.2f, col, 8);

        DrawThickLine(pDevice, cx - 7.0f, cy, cx + 7.0f, cy, 1.4f, col);
        DrawCircleFill(pDevice, cx - 2.5f, cy, 2.2f, col, 8);

        DrawThickLine(pDevice, cx - 7.0f, cy + 4.5f, cx + 7.0f, cy + 4.5f, 1.4f, col);
        DrawCircleFill(pDevice, cx + 2.5f, cy + 4.5f, 2.2f, col, 8);
    }

    inline void DrawIconCheck(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col, float scale = 1.0f)
    {
        const float t = 1.8f * scale;
        const float jx = cx - 1.5f * scale;
        const float jy = cy + 4.0f * scale;
        DrawThickLine(pDevice, cx - 5.0f * scale, cy + 0.5f * scale, jx, jy, t, col);
        DrawCircleFill(pDevice, jx, jy, t * 0.45f, col, 6);
        DrawThickLine(pDevice, jx, jy, cx + 5.5f * scale, cy - 3.5f * scale, t, col);
    }

    inline void DrawIconPets(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        // Cute pet paw print icon (pad + 3 upper toes)
        DrawCircleFill(pDevice, cx, cy + 2.2f, 3.6f, col, 12);
        DrawCircleFill(pDevice, cx - 4.5f, cy - 2.0f, 1.8f, col, 10);
        DrawCircleFill(pDevice, cx, cy - 4.5f, 1.9f, col, 10);
        DrawCircleFill(pDevice, cx + 4.5f, cy - 2.0f, 1.8f, col, 10);
    }
}
