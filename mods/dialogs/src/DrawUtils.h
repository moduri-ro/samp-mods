#pragma once
#include <d3d9.h>
#include <d3dx9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace DrawUtils
{
    struct Vertex2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    inline DWORD ScaleAlpha(DWORD argb, float alphaMul)
    {
        const float a = static_cast<float>((argb >> 24) & 0xFF) * std::clamp(alphaMul, 0.0f, 1.0f);
        const DWORD outA = static_cast<DWORD>(std::clamp(static_cast<int>(a + 0.5f), 0, 255));
        return (outA << 24) | (argb & 0x00FFFFFF);
    }

    inline DWORD MakeColor(int a, int r, int g, int b, float alphaMul = 1.0f)
    {
        const int scaledA = std::clamp(static_cast<int>(a * std::clamp(alphaMul, 0.0f, 1.0f) + 0.5f), 0, 255);
        return D3DCOLOR_ARGB(scaledA, std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    }

    inline DWORD LightenColor(DWORD argb, int delta)
    {
        int a = (argb >> 24) & 0xFF;
        int r = std::clamp(static_cast<int>((argb >> 16) & 0xFF) + delta, 0, 255);
        int g = std::clamp(static_cast<int>((argb >> 8) & 0xFF) + delta, 0, 255);
        int b = std::clamp(static_cast<int>(argb & 0xFF) + delta, 0, 255);
        return D3DCOLOR_ARGB(a, r, g, b);
    }

    inline void Setup2DRenderState(IDirect3DDevice9* pDevice)
    {
        pDevice->SetPixelShader(nullptr);
        pDevice->SetVertexShader(nullptr);
        pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
        pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        pDevice->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
        pDevice->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        pDevice->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
            D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
            D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
        pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    }

    inline void SetFlatStageState(IDirect3DDevice9* pDevice)
    {
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_2D);
    }

    inline void InvalidateRwCache()
    {
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    }

    inline void DrawFilledBox(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        Vertex2D v[4] = {
            { x,     y,     0.0f, 1.0f, color },
            { x + w, y,     0.0f, 1.0f, color },
            { x,     y + h, 0.0f, 1.0f, color },
            { x + w, y + h, 0.0f, 1.0f, color }
        };
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
    }

    inline void DrawGradientBoxV(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD topCol, DWORD botCol)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        Vertex2D v[4] = {
            { x,     y,     0.0f, 1.0f, topCol },
            { x + w, y,     0.0f, 1.0f, topCol },
            { x,     y + h, 0.0f, 1.0f, botCol },
            { x + w, y + h, 0.0f, 1.0f, botCol }
        };
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
    }

    inline void DrawThickLine(IDirect3DDevice9* pDevice, float x1, float y1, float x2, float y2, float thickness, DWORD color)
    {
        if (!pDevice) return;
        const float dx = x2 - x1;
        const float dy = y2 - y1;
        const float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        const float nx = -dy / len * (thickness * 0.5f);
        const float ny =  dx / len * (thickness * 0.5f);

        Vertex2D v[4] = {
            { x1 + nx, y1 + ny, 0.0f, 1.0f, color },
            { x1 - nx, y1 - ny, 0.0f, 1.0f, color },
            { x2 + nx, y2 + ny, 0.0f, 1.0f, color },
            { x2 - nx, y2 - ny, 0.0f, 1.0f, color }
        };
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
    }

    inline void DrawRectOutline(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
    {
        DrawThickLine(pDevice, x, y, x + w, y, thickness, color);
        DrawThickLine(pDevice, x + w, y, x + w, y + h, thickness, color);
        DrawThickLine(pDevice, x + w, y + h, x, y + h, thickness, color);
        DrawThickLine(pDevice, x, y + h, x, y, thickness, color);
    }

    inline void DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        if (r <= 0.5f)
        {
            DrawFilledBox(pDevice, x, y, w, h, color);
            return;
        }

        constexpr int segs = 6;
        Vertex2D verts[(segs + 1) * 4 + 2];
        int count = 0;
        verts[count++] = { x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, color };

        constexpr float pi = 3.14159265f;
        constexpr float halfPi = pi * 0.5f;

        auto addCorner = [&](float cx, float cy, float startAng) {
            for (int i = 0; i <= segs; ++i)
            {
                const float a = startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                verts[count++] = { cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, color };
            }
        };

        addCorner(x + w - r, y + r,     -halfPi);
        addCorner(x + w - r, y + h - r, 0.0f);
        addCorner(x + r,     y + h - r, halfPi);
        addCorner(x + r,     y + r,     pi);
        verts[count++] = verts[1];

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(count - 2), verts, sizeof(Vertex2D));
    }

    inline void DrawRoundedTopRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h));
        if (r <= 0.5f)
        {
            DrawFilledBox(pDevice, x, y, w, h, color);
            return;
        }

        constexpr int segs = 6;
        Vertex2D verts[(segs + 1) * 2 + 4];
        int count = 0;
        verts[count++] = { x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, color };

        constexpr float pi = 3.14159265f;
        constexpr float halfPi = pi * 0.5f;

        for (int i = 0; i <= segs; ++i)
        {
            const float a = -halfPi + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
            verts[count++] = { x + w - r + cosf(a) * r, y + r + sinf(a) * r, 0.0f, 1.0f, color };
        }
        verts[count++] = { x + w, y + h, 0.0f, 1.0f, color };
        verts[count++] = { x,     y + h, 0.0f, 1.0f, color };
        for (int i = 0; i <= segs; ++i)
        {
            const float a = pi + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
            verts[count++] = { x + r + cosf(a) * r, y + r + sinf(a) * r, 0.0f, 1.0f, color };
        }
        verts[count++] = verts[1];

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(count - 2), verts, sizeof(Vertex2D));
    }

    inline void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, float thickness, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        constexpr int segs = 6;
        constexpr int totalPts = (segs + 1) * 4;
        Vertex2D verts[(totalPts + 1) * 2];

        constexpr float pi = 3.14159265f;
        constexpr float halfPi = pi * 0.5f;
        const float rIn = (std::max)(0.0f, r - thickness);

        struct Corner { float cxOut, cyOut, cxIn, cyIn, startAng; };
        const Corner corners[4] = {
            { x + w - r, y + r,     x + w - thickness - rIn, y + thickness + rIn,     -halfPi },
            { x + w - r, y + h - r, x + w - thickness - rIn, y + h - thickness - rIn, 0.0f },
            { x + r,     y + h - r, x + thickness + rIn,     y + h - thickness - rIn, halfPi },
            { x + r,     y + r,     x + thickness + rIn,     y + thickness + rIn,     pi }
        };

        int idx = 0;
        for (int c = 0; c < 4; ++c)
        {
            for (int i = 0; i <= segs; ++i)
            {
                const float a = corners[c].startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                const float ca = cosf(a);
                const float sa = sinf(a);
                verts[idx * 2 + 0] = { corners[c].cxOut + ca * r,   corners[c].cyOut + sa * r,   0.0f, 1.0f, color };
                verts[idx * 2 + 1] = { corners[c].cxIn  + ca * rIn, corners[c].cyIn  + sa * rIn, 0.0f, 1.0f, color };
                ++idx;
            }
        }
        verts[idx * 2 + 0] = verts[0];
        verts[idx * 2 + 1] = verts[1];

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(totalPts * 2), verts, sizeof(Vertex2D));
    }

    inline void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float r, float thickness, DWORD color, int segments = 16)
    {
        constexpr float pi = 3.14159265f;
        float prevX = cx + r;
        float prevY = cy;
        for (int i = 1; i <= segments; ++i)
        {
            const float a = (static_cast<float>(i) / segments) * 2.0f * pi;
            const float px = cx + cosf(a) * r;
            const float py = cy + sinf(a) * r;
            DrawThickLine(pDevice, prevX, prevY, px, py, thickness, color);
            prevX = px;
            prevY = py;
        }
    }

    inline void DrawCircleFill(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color, int segments = 12)
    {
        if (segments > 30) segments = 30;
        constexpr float pi = 3.14159265f;
        Vertex2D v[32];
        v[0] = { cx, cy, 0.0f, 1.0f, color };
        for (int i = 0; i <= segments; ++i)
        {
            const float a = (static_cast<float>(i) / segments) * 2.0f * pi;
            v[i + 1] = { cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, color };
        }
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segments, v, sizeof(Vertex2D));
    }

    inline void DrawIconCross(IDirect3DDevice9* pDevice, float cx, float cy, float r, float thick, DWORD col)
    {
        DrawThickLine(pDevice, cx - r, cy - r, cx + r, cy + r, thick, col);
        DrawThickLine(pDevice, cx + r, cy - r, cx - r, cy + r, thick, col);
    }

    // Cache subpixel coverage at the current UI scale. One draw per icon,
    // independent of game MSAA, with no textures to recreate on reset.
    template<class Shape>
    inline void DrawHeaderGlyph(IDirect3DDevice9* dev, float cx, float cy, float scale, DWORD color, Shape inside)
    {
        struct Pixel { int x,y; float coverage; };
        static std::vector<Pixel> mask;
        static std::vector<Vertex2D> mesh;
        static float cachedScale = 0;
        if (scale <= 0) return;
        if (scale != cachedScale)
        {
            mask.clear();
            const int extent = static_cast<int>(ceilf(9 * scale));
            for (int y = -extent; y < extent; ++y)
                for (int x = -extent; x < extent; ++x)
                {
                    int hits = 0;
                    for (int j = 0; j < 4; ++j)
                        for (int i = 0; i < 4; ++i)
                            hits += inside((x + (i + .5f) / 4) / scale, (y + (j + .5f) / 4) / scale);
                    if (hits) mask.push_back({x,y,hits / 16.f});
                }
            mesh.resize(mask.size() * 6);
            cachedScale = scale;
        }
        const float ox = roundf(cx) - .5f, oy = roundf(cy) - .5f;
        size_t k = 0;
        for (const auto& pixel : mask)
        {
            float x = ox + pixel.x, y = oy + pixel.y;
            DWORD c = ScaleAlpha(color, pixel.coverage);
            Vertex2D a{x,y,0,1,c}, b{x+1,y,0,1,c}, d{x,y+1,0,1,c}, e{x+1,y+1,0,1,c};
            mesh[k++] = a; mesh[k++] = b; mesh[k++] = d;
            mesh[k++] = d; mesh[k++] = b; mesh[k++] = e;
        }
        SetFlatStageState(dev);
        if (!mesh.empty()) dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(mesh.size()/3), mesh.data(), sizeof(Vertex2D));
    }

    inline void DrawIconGear(IDirect3DDevice9* dev, float cx, float cy, float scale, DWORD col)
    {
        DrawHeaderGlyph(dev,cx,cy,scale,col,[](float x,float y) {
            float rr = x*x + y*y;
            if (rr < 4.4f*4.4f) return rr >= 1.45f*1.45f && rr <= 3.f*3.f;
            if (rr <= 6.f*6.f) return true;
            x = fabsf(x); y = fabsf(y);
            return ((std::min)(x,y) <= 1.15f && (std::max)(x,y) <= 7.5f)
                || (fabsf(x-y) <= 1.63f && x+y <= 10.61f);
        });
    }

    inline void DrawIconSearch(IDirect3DDevice9* dev, float cx, float cy, float scale, DWORD col)
    {
        DrawHeaderGlyph(dev,cx,cy,scale,col,[](float x,float y) {
            float dx=x+1.6f, dy=y+1.6f, rr=dx*dx+dy*dy;
            if (rr >= 4.25f*4.25f && rr <= 6.f*6.f) return true;
            float t=std::clamp((x+y)*.5f,2.1f,6.6f);
            return (x-t)*(x-t)+(y-t)*(y-t) <= 1.f;
        });
    }

    inline void DrawIconCopy(IDirect3DDevice9* pDevice, float cx, float cy, float scale, DWORD col)
    {
        const float s = scale;
        DrawRectOutline(pDevice, cx - 2.2f * s, cy - 4.8f * s, 7.6f * s, 9.0f * s, 1.4f * s, col);
        DrawThickLine(pDevice, cx - 5.2f * s, cy - 2.0f * s, cx - 5.2f * s, cy + 5.8f * s, 1.4f * s, col);
        DrawThickLine(pDevice, cx - 5.2f * s, cy + 5.8f * s, cx + 2.2f * s, cy + 5.8f * s, 1.4f * s, col);
    }

    inline void DrawIconEye(IDirect3DDevice9* pDevice, float cx, float cy, float scale, bool revealed, DWORD col)
    {
        const float w = 7.2f * scale;
        const float h = 4.2f * scale;
        DrawThickLine(pDevice, cx - w, cy, cx - w * 0.4f, cy - h, 1.4f * scale, col);
        DrawThickLine(pDevice, cx - w * 0.4f, cy - h, cx + w * 0.4f, cy - h, 1.4f * scale, col);
        DrawThickLine(pDevice, cx + w * 0.4f, cy - h, cx + w, cy, 1.4f * scale, col);
        DrawThickLine(pDevice, cx - w, cy, cx - w * 0.4f, cy + h, 1.4f * scale, col);
        DrawThickLine(pDevice, cx - w * 0.4f, cy + h, cx + w * 0.4f, cy + h, 1.4f * scale, col);
        DrawThickLine(pDevice, cx + w * 0.4f, cy + h, cx + w, cy, 1.4f * scale, col);
        DrawCircleFill(pDevice, cx, cy, 2.2f * scale, col, 10);
        if (revealed)
        {
            DrawThickLine(pDevice, cx - 6.0f * scale, cy + 5.0f * scale, cx + 6.0f * scale, cy - 5.0f * scale, 1.6f * scale, col);
        }
    }

    inline void DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy, float uiScale = 1.0f)
    {
        if (!pDevice) return;
        const float s = std::clamp(uiScale, 0.85f, 2.2f);
        auto drawArrowPoly = [&](float ox, float oy, DWORD color) {
            Vertex2D verts[12] = {
                { ox + 0.0f * s,  oy + 0.0f * s,  0.0f, 1.0f, color },
                { ox + 0.0f * s,  oy + 17.0f * s, 0.0f, 1.0f, color },
                { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
                { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
                { ox + 7.5f * s,  oy + 19.5f * s, 0.0f, 1.0f, color },
                { ox + 10.5f * s, oy + 18.0f * s, 0.0f, 1.0f, color },
                { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
                { ox + 10.5f * s, oy + 18.0f * s, 0.0f, 1.0f, color },
                { ox + 7.5f * s,  oy + 11.5f * s, 0.0f, 1.0f, color },
                { ox + 0.0f * s,  oy + 0.0f * s,  0.0f, 1.0f, color },
                { ox + 4.5f * s,  oy + 13.0f * s, 0.0f, 1.0f, color },
                { ox + 12.0f * s, oy + 12.0f * s, 0.0f, 1.0f, color }
            };
            SetFlatStageState(pDevice);
            pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, verts, sizeof(Vertex2D));
        };
        drawArrowPoly(cx + 1.0f, cy + 1.0f, D3DCOLOR_ARGB(120, 0, 0, 0));
        drawArrowPoly(cx - 1.0f, cy,        D3DCOLOR_ARGB(255, 0, 0, 0));
        drawArrowPoly(cx + 1.0f, cy,        D3DCOLOR_ARGB(255, 0, 0, 0));
        drawArrowPoly(cx,        cy - 1.0f, D3DCOLOR_ARGB(255, 0, 0, 0));
        drawArrowPoly(cx,        cy + 1.0f, D3DCOLOR_ARGB(255, 0, 0, 0));
        drawArrowPoly(cx,        cy,        D3DCOLOR_ARGB(255, 235, 235, 240));
    }
}
