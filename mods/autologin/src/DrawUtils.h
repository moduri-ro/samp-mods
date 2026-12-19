#pragma once
#include <d3d9.h>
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

    inline void SetFlatStageState(IDirect3DDevice9* pDevice)
    {
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_2D);
    }

    inline void Setup2DRenderState(IDirect3DDevice9* pDevice)
    {
        pDevice->SetVertexShader(nullptr);
        pDevice->SetPixelShader(nullptr);
        pDevice->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
        pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        pDevice->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
        SetFlatStageState(pDevice);
    }

    inline void InvalidateRenderWareCache()
    {
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    }

    inline void DrawFilledBox(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD col)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        Vertex2D v[4] = {
            { x,     y,     0.0f, 1.0f, col },
            { x + w, y,     0.0f, 1.0f, col },
            { x,     y + h, 0.0f, 1.0f, col },
            { x + w, y + h, 0.0f, 1.0f, col }
        };
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
    }

    inline void DrawThickLine(IDirect3DDevice9* pDevice, float x1, float y1, float x2, float y2, float thickness, DWORD col)
    {
        if (!pDevice || thickness <= 0.0f) return;
        const float dx = x2 - x1;
        const float dy = y2 - y1;
        const float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        const float nx = (-dy / len) * (thickness * 0.5f);
        const float ny = ( dx / len) * (thickness * 0.5f);
        Vertex2D v[4] = {
            { x1 + nx, y1 + ny, 0.0f, 1.0f, col },
            { x1 - nx, y1 - ny, 0.0f, 1.0f, col },
            { x2 + nx, y2 + ny, 0.0f, 1.0f, col },
            { x2 - nx, y2 - ny, 0.0f, 1.0f, col }
        };
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
    }

    inline void DrawIconCross(IDirect3DDevice9* pDevice, float cx, float cy, float halfSize, float thickness, DWORD col)
    {
        DrawThickLine(pDevice, cx - halfSize, cy - halfSize, cx + halfSize, cy + halfSize, thickness, col);
        DrawThickLine(pDevice, cx + halfSize, cy - halfSize, cx - halfSize, cy + halfSize, thickness, col);
    }

    inline void DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD col)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        if (r <= 0.5f)
        {
            DrawFilledBox(pDevice, x, y, w, h, col);
            return;
        }
        constexpr int segs = 8;
        std::vector<Vertex2D> verts;
        verts.reserve((segs + 1) * 4 + 2);
        verts.push_back({ x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, col });

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;
        auto addCorner = [&](float cx, float cy, float startAng) {
            for (int i = 0; i <= segs; ++i)
            {
                const float a = startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                verts.push_back({ cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, col });
            }
        };
        addCorner(x + w - r, y + r,     -halfPi);
        addCorner(x + w - r, y + h - r,  0.0f);
        addCorner(x + r,     y + h - r,  halfPi);
        addCorner(x + r,     y + r,      pi);
        verts.push_back(verts[1]);

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(verts.size() - 2), verts.data(), sizeof(Vertex2D));
    }

    inline void DrawTopRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD col)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h));
        if (r <= 0.5f)
        {
            DrawFilledBox(pDevice, x, y, w, h, col);
            return;
        }
        constexpr int segs = 8;
        std::vector<Vertex2D> verts;
        verts.reserve((segs + 1) * 2 + 4);
        verts.push_back({ x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, col });

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;
        auto addCorner = [&](float cx, float cy, float startAng) {
            for (int i = 0; i <= segs; ++i)
            {
                const float a = startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                verts.push_back({ cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, col });
            }
        };
        addCorner(x + w - r, y + r, -halfPi); // top-right
        verts.push_back({ x + w, y + h, 0.0f, 1.0f, col }); // bottom-right (square)
        verts.push_back({ x,     y + h, 0.0f, 1.0f, col }); // bottom-left (square)
        addCorner(x + r,     y + r,  pi);     // top-left
        verts.push_back(verts[1]);

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(verts.size() - 2), verts.data(), sizeof(Vertex2D));
    }

    inline void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, float thickness, DWORD col)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        constexpr int segs = 8;
        const int totalPts = (segs + 1) * 4;
        std::vector<Vertex2D> verts((totalPts + 1) * 2);

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;
        const float rIn = (std::max)(0.0f, r - thickness);

        struct Corner { float cxOut, cyOut, cxIn, cyIn, startAng; };
        Corner corners[4] = {
            { x + w - r, y + r,     x + w - thickness - rIn, y + thickness + rIn,     -halfPi },
            { x + w - r, y + h - r, x + w - thickness - rIn, y + h - thickness - rIn,  0.0f },
            { x + r,     y + h - r, x + thickness + rIn,     y + h - thickness - rIn,  halfPi },
            { x + r,     y + r,     x + thickness + rIn,     y + thickness + rIn,      pi }
        };

        int idx = 0;
        for (int c = 0; c < 4; ++c)
        {
            for (int i = 0; i <= segs; ++i)
            {
                const float a = corners[c].startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                const float ca = cosf(a);
                const float sa = sinf(a);
                verts[idx * 2 + 0] = { corners[c].cxOut + ca * r,   corners[c].cyOut + sa * r,   0.0f, 1.0f, col };
                verts[idx * 2 + 1] = { corners[c].cxIn  + ca * rIn, corners[c].cyIn  + sa * rIn, 0.0f, 1.0f, col };
                ++idx;
            }
        }
        verts[idx * 2 + 0] = verts[0];
        verts[idx * 2 + 1] = verts[1];

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(totalPts * 2), verts.data(), sizeof(Vertex2D));
    }

    inline void DrawVectorCursor(IDirect3DDevice9* pDevice, float x, float y, float s)
    {
        Vertex2D fill[3] = {
            { x,             y,              0.0f, 1.0f, 0xFFFFFFFF },
            { x + 14.0f * s, y + 10.0f * s,  0.0f, 1.0f, 0xFFFFFFFF },
            { x + 5.0f * s,  y + 14.5f * s,  0.0f, 1.0f, 0xFFFFFFFF }
        };
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, fill, sizeof(Vertex2D));
        DrawThickLine(pDevice, x, y, x + 14.0f * s, y + 10.0f * s, 1.4f * s, 0xFF0A0A0E);
        DrawThickLine(pDevice, x + 14.0f * s, y + 10.0f * s, x + 5.0f * s, y + 14.5f * s, 1.4f * s, 0xFF0A0A0E);
        DrawThickLine(pDevice, x + 5.0f * s, y + 14.5f * s, x, y, 1.4f * s, 0xFF0A0A0E);
    }
}
