#pragma once
#include <d3d9.h>
#include <d3dx9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DrawUtils
{
    struct Vertex2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    struct Vertex2DTex
    {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    constexpr DWORD FVF_2D_TEX = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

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

    inline void DrawTexturedQuad(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTex,
                                 float x, float y, float w, float h, DWORD tint = 0xFFFFFFFF)
    {
        if (!pDevice || !pTex || w <= 0.0f || h <= 0.0f) return;
        Vertex2DTex v[4] = {
            { x - 0.5f,     y - 0.5f,     0.0f, 1.0f, tint, 0.0f, 0.0f },
            { x + w - 0.5f, y - 0.5f,     0.0f, 1.0f, tint, 1.0f, 0.0f },
            { x - 0.5f,     y + h - 0.5f, 0.0f, 1.0f, tint, 0.0f, 1.0f },
            { x + w - 0.5f, y + h - 0.5f, 0.0f, 1.0f, tint, 1.0f, 1.0f }
        };
        pDevice->SetTexture(0, pTex);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        pDevice->SetFVF(FVF_2D_TEX);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2DTex));
        SetFlatStageState(pDevice);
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
        const float cx1 = x + r, cy1 = y + r;
        const float cx2 = x + w - r, cy2 = y + r;
        const float cx3 = x + w - r, cy3 = y + h - r;
        const float cx4 = x + r, cy4 = y + h - r;
        const float pi = 3.14159265f;

        verts[0] = { x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, color };
        int idx = 1;

        for (int i = 0; i <= segs; ++i)
        {
            float a = pi * 1.5f + (pi * 0.5f) * (static_cast<float>(i) / segs);
            verts[idx++] = { cx2 + cosf(a) * r, cy2 + sinf(a) * r, 0.0f, 1.0f, color };
        }
        for (int i = 0; i <= segs; ++i)
        {
            float a = 0.0f + (pi * 0.5f) * (static_cast<float>(i) / segs);
            verts[idx++] = { cx3 + cosf(a) * r, cy3 + sinf(a) * r, 0.0f, 1.0f, color };
        }
        for (int i = 0; i <= segs; ++i)
        {
            float a = pi * 0.5f + (pi * 0.5f) * (static_cast<float>(i) / segs);
            verts[idx++] = { cx4 + cosf(a) * r, cy4 + sinf(a) * r, 0.0f, 1.0f, color };
        }
        for (int i = 0; i <= segs; ++i)
        {
            float a = pi * 1.0f + (pi * 0.5f) * (static_cast<float>(i) / segs);
            verts[idx++] = { cx1 + cosf(a) * r, cy1 + sinf(a) * r, 0.0f, 1.0f, color };
        }
        verts[idx] = verts[1];

        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, idx - 1, verts, sizeof(Vertex2D));
    }

    inline void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, float thickness, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = (std::min)(r, (std::min)(w * 0.5f, h * 0.5f));
        if (r <= 0.5f)
        {
            DrawRectOutline(pDevice, x, y, w, h, thickness, color);
            return;
        }

        const float cx1 = x + r, cy1 = y + r;
        const float cx2 = x + w - r, cy2 = y + r;
        const float cx3 = x + w - r, cy3 = y + h - r;
        const float cx4 = x + r, cy4 = y + h - r;
        const float pi = 3.14159265f;
        constexpr int segs = 6;

        DrawThickLine(pDevice, cx1, y, cx2, y, thickness, color);
        DrawThickLine(pDevice, x + w, cy2, x + w, cy3, thickness, color);
        DrawThickLine(pDevice, cx3, y + h, cx4, y + h, thickness, color);
        DrawThickLine(pDevice, x, cy4, x, cy1, thickness, color);

        auto drawArc = [&](float cx, float cy, float startAng) {
            float prevX = cx + cosf(startAng) * r;
            float prevY = cy + sinf(startAng) * r;
            for (int i = 1; i <= segs; ++i)
            {
                float a = startAng + (pi * 0.5f) * (static_cast<float>(i) / segs);
                float px = cx + cosf(a) * r;
                float py = cy + sinf(a) * r;
                DrawThickLine(pDevice, prevX, prevY, px, py, thickness, color);
                prevX = px;
                prevY = py;
            }
        };

        drawArc(cx2, cy2, pi * 1.5f);
        drawArc(cx3, cy3, 0.0f);
        drawArc(cx4, cy4, pi * 0.5f);
        drawArc(cx1, cy1, pi);
    }

    inline void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float r, float thickness, DWORD color, int segments = 16)
    {
        if (!pDevice || r <= 0.0f) return;
        const float pi = 3.14159265f;
        float prevX = cx + r;
        float prevY = cy;
        for (int i = 1; i <= segments; ++i)
        {
            float a = (pi * 2.0f) * (static_cast<float>(i) / segments);
            float px = cx + cosf(a) * r;
            float py = cy + sinf(a) * r;
            DrawThickLine(pDevice, prevX, prevY, px, py, thickness, color);
            prevX = px;
            prevY = py;
        }
    }

    inline void DrawCircleFill(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color, int segments = 12)
    {
        if (!pDevice || r <= 0.0f) return;
        const float pi = 3.14159265f;
        const int maxSegs = (std::min)(segments, 32);
        Vertex2D verts[34];
        verts[0] = { cx, cy, 0.0f, 1.0f, color };
        for (int i = 0; i <= maxSegs; ++i)
        {
            float a = (pi * 2.0f) * (static_cast<float>(i) / maxSegs);
            verts[i + 1] = { cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, color };
        }
        SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, maxSegs, verts, sizeof(Vertex2D));
    }

    inline void DrawIconCross(IDirect3DDevice9* pDevice, float cx, float cy, float sz, float thickness, DWORD color)
    {
        DrawThickLine(pDevice, cx - sz, cy - sz, cx + sz, cy + sz, thickness, color);
        DrawThickLine(pDevice, cx + sz, cy - sz, cx - sz, cy + sz, thickness, color);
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
        drawArrowPoly(cx,        cy,        D3DCOLOR_ARGB(255, 235, 235, 245));
    }
}
