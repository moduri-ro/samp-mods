#pragma once
#include <d3d9.h>
#include <cmath>

namespace MenuIcons
{
    struct IconVertex
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_ICON = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    inline void DrawThickLine(IDirect3DDevice9* pDevice, float x1, float y1, float x2, float y2, float thickness, DWORD color)
    {
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        float nx = -dy / len * (thickness * 0.5f);
        float ny =  dx / len * (thickness * 0.5f);

        IconVertex v[4] = {
            { x1 + nx, y1 + ny, 0.0f, 1.0f, color },
            { x1 - nx, y1 - ny, 0.0f, 1.0f, color },
            { x2 + nx, y2 + ny, 0.0f, 1.0f, color },
            { x2 - nx, y2 - ny, 0.0f, 1.0f, color }
        };
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_ICON);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(IconVertex));
    }

    inline void DrawRectOutline(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
    {
        DrawThickLine(pDevice, x, y, x + w, y, thickness, color);
        DrawThickLine(pDevice, x + w, y, x + w, y + h, thickness, color);
        DrawThickLine(pDevice, x + w, y + h, x, y + h, thickness, color);
        DrawThickLine(pDevice, x, y + h, x, y, thickness, color);
    }

    inline void DrawFilledBox(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
    {
        IconVertex v[4] = {
            { x,     y,     0.0f, 1.0f, color },
            { x + w, y,     0.0f, 1.0f, color },
            { x,     y + h, 0.0f, 1.0f, color },
            { x + w, y + h, 0.0f, 1.0f, color }
        };
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_ICON);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(IconVertex));
    }

    inline void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float r, float thickness, DWORD color, int segments = 16)
    {
        const float pi = 3.14159265f;
        float prevX = cx + r;
        float prevY = cy;
        for (int i = 1; i <= segments; ++i)
        {
            float a = (static_cast<float>(i) / segments) * 2.0f * pi;
            float px = cx + cosf(a) * r;
            float py = cy + sinf(a) * r;
            DrawThickLine(pDevice, prevX, prevY, px, py, thickness, color);
            prevX = px;
            prevY = py;
        }
    }

    inline void DrawCircleFill(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color, int segments = 12)
    {
        const float pi = 3.14159265f;
        IconVertex v[32];
        v[0] = { cx, cy, 0.0f, 1.0f, color };
        for (int i = 0; i <= segments; ++i)
        {
            float a = (static_cast<float>(i) / segments) * 2.0f * pi;
            v[i + 1] = { cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, color };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_ICON);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segments, v, sizeof(IconVertex));
    }

    // 1. HUD Card Icon
    inline void DrawIconHUD(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.5f, cy - 6.0f, 15.0f, 12.0f, 1.5f, col);
        DrawFilledBox(pDevice, cx - 5.0f, cy - 3.5f, 3.5f, 3.5f, col);
        DrawThickLine(pDevice, cx, cy - 2.0f, cx + 5.0f, cy - 2.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 5.0f, cy + 2.5f, cx + 5.0f, cy + 2.5f, 1.5f, col);
    }

    // 2. Speedometer Gauge Icon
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
        DrawCircleFill(pDevice, cx, cy + 1.0f, 1.5f, col, 6);
        DrawThickLine(pDevice, cx, cy + 1.0f, cx + 4.0f, cy - 3.5f, 1.5f, col);
    }

    // 3. Map (M) Folded Map Icon
    inline void DrawIconMap(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        const float w = 7.0f;
        const float h = 6.0f;
        DrawThickLine(pDevice, cx - w, cy - h + 1.5f, cx - w / 3.0f, cy - h, 1.5f, col);
        DrawThickLine(pDevice, cx - w / 3.0f, cy - h, cx + w / 3.0f, cy - h + 1.5f, 1.5f, col);
        DrawThickLine(pDevice, cx + w / 3.0f, cy - h + 1.5f, cx + w, cy - h, 1.5f, col);

        DrawThickLine(pDevice, cx - w, cy + h, cx - w / 3.0f, cy + h - 1.5f, 1.5f, col);
        DrawThickLine(pDevice, cx - w / 3.0f, cy + h - 1.5f, cx + w / 3.0f, cy + h, 1.5f, col);
        DrawThickLine(pDevice, cx + w / 3.0f, cy + h, cx + w, cy + h - 1.5f, 1.5f, col);

        DrawThickLine(pDevice, cx - w, cy - h + 1.5f, cx - w, cy + h, 1.5f, col);
        DrawThickLine(pDevice, cx - w / 3.0f, cy - h, cx - w / 3.0f, cy + h - 1.5f, 1.2f, col);
        DrawThickLine(pDevice, cx + w / 3.0f, cy - h + 1.5f, cx + w / 3.0f, cy + h, 1.2f, col);
        DrawThickLine(pDevice, cx + w, cy - h, cx + w, cy + h - 1.5f, 1.5f, col);
    }

    // 4. Crosshair / Overwatch Icon
    inline void DrawIconCrosshair(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 6.5f, 1.5f, col, 14);
        DrawThickLine(pDevice, cx - 8.5f, cy, cx - 3.5f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx + 3.5f, cy, cx + 8.5f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx, cy - 8.5f, cx, cy - 3.5f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy + 3.5f, cx, cy + 8.5f, 1.5f, col);
        DrawCircleFill(pDevice, cx, cy, 1.5f, col, 6);
    }

    // 5. Radar / Minimap Icon
    inline void DrawIconRadar(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 7.5f, 1.5f, col, 16);
        DrawCircleFill(pDevice, cx, cy, 1.8f, col, 6);
        DrawThickLine(pDevice, cx, cy, cx + 5.5f, cy - 4.5f, 1.5f, col);
    }

    // 6. Dialogs Icon
    inline void DrawIconDialogs(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.5f, cy - 5.5f, 15.0f, 11.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 7.5f, cy - 1.8f, cx + 7.5f, cy - 1.8f, 1.3f, col);
        DrawThickLine(pDevice, cx - 4.5f, cy + 1.5f, cx + 4.5f, cy + 1.5f, 1.3f, col);
    }

    // 6b. 3D Grass Icon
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

    // 6c. SAMP Fixes Icon
    inline void DrawIconFixes(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawThickLine(pDevice, cx - 7.0f, cy + 5.5f, cx + 7.0f, cy + 5.5f, 1.5f, col);
        DrawRectOutline(pDevice, cx - 4.5f, cy - 2.0f, 9.0f, 6.5f, 1.3f, col);
        DrawCircleOutline(pDevice, cx, cy - 2.0f, 4.5f, 1.3f, col, 12);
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
        DrawThickLine(pDevice, cx - 7.0f, cy - 4.5f, cx + 7.0f, cy - 4.5f, 1.4f, col);
        DrawCircleFill(pDevice, cx + 2.5f, cy - 4.5f, 2.2f, col, 8);
        DrawThickLine(pDevice, cx - 7.0f, cy, cx + 7.0f, cy, 1.4f, col);
        DrawCircleFill(pDevice, cx - 2.5f, cy, 2.2f, col, 8);
        DrawThickLine(pDevice, cx - 7.0f, cy + 4.5f, cx + 7.0f, cy + 4.5f, 1.4f, col);
        DrawCircleFill(pDevice, cx + 2.5f, cy + 4.5f, 2.2f, col, 8);
    }

    // 7. Checkmark Icon for Selected Items
    inline void DrawIconCheck(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col, float scale = 1.0f)
    {
        const float t = 1.8f * scale;
        const float jx = cx - 1.5f * scale;
        const float jy = cy + 4.0f * scale;
        DrawThickLine(pDevice, cx - 5.0f * scale, cy + 0.5f * scale, jx, jy, t, col);
        DrawCircleFill(pDevice, jx, jy, t * 0.45f, col, 6);
        DrawThickLine(pDevice, jx, jy, cx + 5.5f * scale, cy - 3.5f * scale, t, col);
    }
}
