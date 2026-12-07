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

    inline void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float r, float thickness, DWORD color, int segs = 16)
    {
        const float step = 6.2831853f / static_cast<float>(segs);
        float px = cx + r;
        float py = cy;
        for (int i = 1; i <= segs; ++i)
        {
            float ang = static_cast<float>(i) * step;
            float nx = cx + cosf(ang) * r;
            float ny = cy + sinf(ang) * r;
            DrawThickLine(pDevice, px, py, nx, ny, thickness, color);
            px = nx;
            py = ny;
        }
    }

    inline void DrawCircleFill(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color, int segs = 12)
    {
        IconVertex v[24];
        v[0] = { cx, cy, 0.0f, 1.0f, color };
        const float step = 6.2831853f / static_cast<float>(segs);
        for (int i = 0; i <= segs; ++i)
        {
            float ang = static_cast<float>(i) * step;
            v[i + 1] = { cx + cosf(ang) * r, cy + sinf(ang) * r, 0.0f, 1.0f, color };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_ICON);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segs, v, sizeof(IconVertex));
    }

    // 1. HUD Mod Icon (20x16 centered at cx, cy)
    inline void DrawIconHUD(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 10.0f, cy - 8.0f, 20.0f, 16.0f, 1.5f, col);
        DrawFilledBox(pDevice, cx + 2.0f, cy - 5.0f, 6.0f, 5.0f, col);
        DrawFilledBox(pDevice, cx - 7.0f, cy - 2.0f, 6.0f, 2.0f, col);
        DrawFilledBox(pDevice, cx - 7.0f, cy + 2.0f, 12.0f, 2.0f, col);
    }

    // 2. Speedometer Gauge Icon (Radius 8px)
    inline void DrawIconGauge(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        const int segs = 12;
        const float startAng = 2.356194f; // 135 deg
        const float endAng = 7.068583f;   // 405 deg
        const float step = (endAng - startAng) / static_cast<float>(segs);
        float px = cx + cosf(startAng) * 8.0f;
        float py = cy + sinf(startAng) * 8.0f;
        for (int i = 1; i <= segs; ++i)
        {
            float ang = startAng + static_cast<float>(i) * step;
            float nx = cx + cosf(ang) * 8.0f;
            float ny = cy + sinf(ang) * 8.0f;
            DrawThickLine(pDevice, px, py, nx, ny, 1.5f, col);
            px = nx;
            py = ny;
        }
        DrawCircleFill(pDevice, cx, cy + 1.0f, 2.0f, col, 8);
        DrawThickLine(pDevice, cx, cy + 1.0f, cx + 5.0f, cy - 4.5f, 1.5f, col);
    }

    // 3. Map Folded Icon (18x16)
    inline void DrawIconMap(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        float x0 = cx - 9.0f, y0t = cy - 6.0f, y0b = cy + 7.0f;
        float x1 = cx - 3.0f, y1t = cy - 8.0f, y1b = cy + 5.0f;
        float x2 = cx + 3.0f, y2t = cy - 6.0f, y2b = cy + 7.0f;
        float x3 = cx + 9.0f, y3t = cy - 8.0f, y3b = cy + 5.0f;

        DrawThickLine(pDevice, x0, y0t, x1, y1t, 1.5f, col);
        DrawThickLine(pDevice, x1, y1t, x2, y2t, 1.5f, col);
        DrawThickLine(pDevice, x2, y2t, x3, y3t, 1.5f, col);

        DrawThickLine(pDevice, x0, y0b, x1, y1b, 1.5f, col);
        DrawThickLine(pDevice, x1, y1b, x2, y2b, 1.5f, col);
        DrawThickLine(pDevice, x2, y2b, x3, y3b, 1.5f, col);

        DrawThickLine(pDevice, x0, y0t, x0, y0b, 1.5f, col);
        DrawThickLine(pDevice, x1, y1t, x1, y1b, 1.5f, col);
        DrawThickLine(pDevice, x2, y2t, x2, y2b, 1.5f, col);
        DrawThickLine(pDevice, x3, y3t, x3, y3b, 1.5f, col);
    }

    // 3b. Overwatch Crosshair Icon
    inline void DrawIconCrosshair(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 7.5f, 1.5f, col);
        DrawCircleFill(pDevice, cx, cy, 1.5f, col, 6);
        DrawThickLine(pDevice, cx - 10.0f, cy, cx - 4.0f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx + 4.0f, cy, cx + 10.0f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx, cy - 10.0f, cx, cy - 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy + 4.0f, cx, cy + 10.0f, 1.5f, col);
    }

    // 4. Reset Icon (Circular arrow)
    inline void DrawIconRadar(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 7.5f, 1.5f, col, 16);
        DrawCircleFill(pDevice, cx, cy, 1.8f, col, 6);
        DrawThickLine(pDevice, cx, cy, cx + 5.5f, cy - 4.5f, 1.5f, col);
    }

    inline void DrawIconReset(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        const int segs = 12;
        const float startAng = 0.8f;
        const float endAng = 5.7f;
        const float step = (endAng - startAng) / static_cast<float>(segs);
        float px = cx + cosf(startAng) * 7.0f;
        float py = cy + sinf(startAng) * 7.0f;
        for (int i = 1; i <= segs; ++i)
        {
            float ang = startAng + static_cast<float>(i) * step;
            float nx = cx + cosf(ang) * 7.0f;
            float ny = cy + sinf(ang) * 7.0f;
            DrawThickLine(pDevice, px, py, nx, ny, 1.5f, col);
            px = nx;
            py = ny;
        }
        DrawThickLine(pDevice, px, py, px + 4.0f, py - 1.0f, 1.5f, col);
        DrawThickLine(pDevice, px, py, px + 1.0f, py + 4.0f, 1.5f, col);
    }

    // 5. Category: Style / Palette Icon
    inline void DrawIconStyle(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 7.5f, 1.5f, col);
        DrawCircleFill(pDevice, cx - 3.0f, cy - 2.5f, 1.5f, col, 6);
        DrawCircleFill(pDevice, cx + 3.0f, cy - 2.5f, 1.5f, col, 6);
        DrawCircleFill(pDevice, cx, cy + 3.0f, 1.5f, col, 6);
    }

    // 6. Category: Bars / Fist
    inline void DrawIconBars(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawFilledBox(pDevice, cx - 7.0f, cy - 3.0f, 3.0f, 10.0f, col);
        DrawFilledBox(pDevice, cx - 1.5f, cy - 7.0f, 3.0f, 14.0f, col);
        DrawFilledBox(pDevice, cx + 4.0f, cy - 5.0f, 3.0f, 12.0f, col);
    }

    // 7. Category: Move / Position (4-way arrows)
    inline void DrawIconMove(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawThickLine(pDevice, cx - 7.0f, cy, cx + 7.0f, cy, 1.5f, col);
        DrawThickLine(pDevice, cx, cy - 7.0f, cx, cy + 7.0f, 1.5f, col);

        DrawThickLine(pDevice, cx - 7.0f, cy, cx - 4.5f, cy - 2.5f, 1.5f, col);
        DrawThickLine(pDevice, cx - 7.0f, cy, cx - 4.5f, cy + 2.5f, 1.5f, col);

        DrawThickLine(pDevice, cx + 7.0f, cy, cx + 4.5f, cy - 2.5f, 1.5f, col);
        DrawThickLine(pDevice, cx + 7.0f, cy, cx + 4.5f, cy + 2.5f, 1.5f, col);

        DrawThickLine(pDevice, cx, cy - 7.0f, cx - 2.5f, cy - 4.5f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy - 7.0f, cx + 2.5f, cy - 4.5f, 1.5f, col);

        DrawThickLine(pDevice, cx, cy + 7.0f, cx - 2.5f, cy + 4.5f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy + 7.0f, cx + 2.5f, cy + 4.5f, 1.5f, col);
    }

    // 8. Category: Clock & Info
    inline void DrawIconClock(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleOutline(pDevice, cx, cy, 7.5f, 1.5f, col);
        DrawCircleFill(pDevice, cx, cy, 1.5f, col, 6);
        DrawThickLine(pDevice, cx, cy, cx, cy - 4.5f, 1.5f, col);
        DrawThickLine(pDevice, cx, cy, cx + 4.0f, cy + 1.0f, 1.5f, col);
    }

    // 9. Category: GPS Route
    inline void DrawIconRoute(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawCircleFill(pDevice, cx - 5.5f, cy + 5.5f, 2.0f, col, 6);
        DrawCircleFill(pDevice, cx + 5.5f, cy - 5.5f, 2.0f, col, 6);
        DrawThickLine(pDevice, cx - 5.5f, cy + 5.5f, cx - 1.0f, cy + 5.5f, 1.5f, col);
        DrawThickLine(pDevice, cx - 1.0f, cy + 5.5f, cx + 1.0f, cy - 5.5f, 1.5f, col);
        DrawThickLine(pDevice, cx + 1.0f, cy - 5.5f, cx + 5.5f, cy - 5.5f, 1.5f, col);
    }

    // 10. Category: Keybind / Pointer
    inline void DrawIconKey(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.0f, cy - 7.0f, 14.0f, 14.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 3.0f, cy - 4.0f, cx - 3.0f, cy + 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 3.0f, cy, cx + 3.0f, cy - 4.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 3.0f, cy, cx + 3.0f, cy + 4.0f, 1.5f, col);
       }

    // 11. Dialogs Icon
    inline void DrawIconDialogs(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawRectOutline(pDevice, cx - 7.5f, cy - 5.5f, 15.0f, 11.0f, 1.5f, col);
        DrawThickLine(pDevice, cx - 7.5f, cy - 1.8f, cx + 7.5f, cy - 1.8f, 1.3f, col);
        DrawThickLine(pDevice, cx - 4.5f, cy + 1.5f, cx + 4.5f, cy + 1.5f, 1.3f, col);
    }

    // 11b. 3D Grass Icon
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

    // 11c. SAMP Fixes Icon
    inline void DrawIconFixes(IDirect3DDevice9* pDevice, float cx, float cy, DWORD col)
    {
        DrawThickLine(pDevice, cx - 7.0f, cy + 5.5f, cx + 7.0f, cy + 5.5f, 1.5f, col);
        DrawRectOutline(pDevice, cx - 4.5f, cy - 2.0f, 9.0f, 6.5f, 1.3f, col);
        DrawCircleOutline(pDevice, cx, cy - 2.0f, 4.5f, 1.3f, col, 12);
        DrawThickLine(pDevice, cx - 6.5f, cy - 5.5f, cx - 4.0f, cy - 3.5f, 1.3f, col);
        DrawThickLine(pDevice, cx, cy - 7.5f, cx, cy - 4.5f, 1.3f, col);
        DrawThickLine(pDevice, cx + 6.5f, cy - 5.5f, cx + 4.0f, cy - 3.5f, 1.3f, col);
    }

    // 12. Checkmark Icon for Selected Items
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
