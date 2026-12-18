/*****************************************************************************
 *
 *  PROJECT:     The-Definitive-UI
 *  FILE:        source/Radar/render/draw/DxDrawPrimitives.cpp
 *  PURPOSE:     D3D9 primitives with full render-state save / restore
 *
 *****************************************************************************/

#include "DxDrawPrimitives.h"
#include "ColorUtils.h"
#include "MathUtils.h"
#include "RadarGeometry.h"
#include "Config.h"
#include "PerfLog.h"
#include <cmath>

DxDrawPrimitives::DxDrawPrimitives(LPDIRECT3DDEVICE9 pDevice)
    : m_pDevice(pDevice)
    , m_pResources(nullptr)
    , m_bInitialized(false)
    , m_inImage3DBatch(false)
    , m_inImage3DFastMode(false)
    , m_inSurface2DBatch(false)
    , m_surfaceTssMode(0)
    , m_pLineSmoothDecl(nullptr)
    , m_pUnitQuadVB(nullptr)
{
}

DxDrawPrimitives::~DxDrawPrimitives()
{
    Shutdown();
}

bool DxDrawPrimitives::Initialize()
{
    if (!m_pDevice)
        return false;
    m_bInitialized = true;
    return true;
}

void DxDrawPrimitives::CacheEffectHandles()
{
    if (!m_pResources)
        return;

    if (LPD3DXEFFECT e = m_pResources->pTriangleEffect)
    {
        m_hTriWvp        = e->GetParameterByName(nullptr, "WorldViewProj");
        m_hTriRadarSize  = e->GetParameterByName(nullptr, "RadarSize");
        m_hTriCornerRad  = e->GetParameterByName(nullptr, "CornerRadius");
        m_hTriTex        = e->GetParameterByName(nullptr, "sTexture");
        m_hTriTechCircle = e->GetTechniqueByName("Circle");
        m_hTriTechSimple = e->GetTechniqueByName("SimpleTexture");
    }
    if (LPD3DXEFFECT e = m_pResources->pBorderEffect)
    {
        m_hBdrWvp        = e->GetParameterByName(nullptr, "WorldViewProj");
        m_hBdrRadarSize  = e->GetParameterByName(nullptr, "BorderSize");
        m_hBdrThickness  = e->GetParameterByName(nullptr, "BorderThicknessPixels");
        m_hBdrCornerRad  = e->GetParameterByName(nullptr, "CornerRadius");
        m_hBdrTechCircle = e->GetTechniqueByName("Border");
        m_hBdrTechBorder = e->GetTechniqueByName("SquareBorder");
    }
    if (LPD3DXEFFECT e = m_pResources->pImage3DEffect)
    {
        m_hImg3dElemPos    = e->GetParameterByName(nullptr, "sElementPosition");
        m_hImg3dElemRot    = e->GetParameterByName(nullptr, "sElementRotation");
        m_hImg3dElemSize   = e->GetParameterByName(nullptr, "sElementSize");
        m_hImg3dScrRes     = e->GetParameterByName(nullptr, "sScrRes");
        m_hImg3dCamPos     = e->GetParameterByName(nullptr, "sCameraInputPosition");
        m_hImg3dCamRot     = e->GetParameterByName(nullptr, "sCameraInputRotation");
        m_hImg3dFov        = e->GetParameterByName(nullptr, "sFov");
        m_hImg3dClip       = e->GetParameterByName(nullptr, "sClip");
        m_hImg3dProjAspect = e->GetParameterByName(nullptr, "sProjectionAspect");
        m_hImg3dFlatProj   = e->GetParameterByName(nullptr, "sFlatProjection");
        m_hImg3dTexColor   = e->GetParameterByName(nullptr, "sTexColor");
        m_hImg3dWvp        = e->GetParameterByName(nullptr, "WorldViewProj");
        m_hImg3dTech       = e->GetTechniqueByName("Image3D");
        m_hImg3dTechFast   = e->GetTechniqueByName("Image3DFast");
        m_hImg3dTechWorld  = e->GetTechniqueByName("Image3DWorld");
    }
    if (LPD3DXEFFECT e = m_pResources->pGreenSquareEffect)
    {
        m_hGreenWvp  = e->GetParameterByName(nullptr, "WorldViewProj");
        m_hGreenFill = e->GetParameterByName(nullptr, "FillLevel");
        m_hGreenTex  = e->GetParameterByName(nullptr, "sTexture");
        m_hGreenTech = e->GetTechniqueByName("GreenSquareFill");
    }
    if (LPD3DXEFFECT e = m_pResources->pLineSmoothEffect)
    {
        m_hLineSmoothWvp  = e->GetParameterByName(nullptr, "WorldViewProj");
        m_hLineSmoothTech = e->GetTechniqueByName("LineSmooth");
    }
    if (LPD3DXEFFECT e = m_pResources->pLineEffect)
    {
        m_hLineWvp  = e->GetParameterByName(nullptr, "WorldViewProj");
        m_hLineTech = e->GetTechniqueByName("Line");
    }
}

void DxDrawPrimitives::EnsureUnitQuadVB()
{
    if (m_pUnitQuadVB || !m_pDevice)
        return;

    static const Image3DVertex kQuadVerts[6] = {
        { -0.5f, -0.5f, 0.0f, 0xFFFFFFFF, 0.0f, 1.0f },
        { -0.5f,  0.5f, 0.0f, 0xFFFFFFFF, 0.0f, 0.0f },
        {  0.5f, -0.5f, 0.0f, 0xFFFFFFFF, 1.0f, 1.0f },
        { -0.5f,  0.5f, 0.0f, 0xFFFFFFFF, 0.0f, 0.0f },
        {  0.5f,  0.5f, 0.0f, 0xFFFFFFFF, 1.0f, 0.0f },
        {  0.5f, -0.5f, 0.0f, 0xFFFFFFFF, 1.0f, 1.0f }
    };
    if (SUCCEEDED(m_pDevice->CreateVertexBuffer(sizeof(kQuadVerts), 0, D3DFVF_XYZ | D3DFVF_TEX1 | D3DFVF_DIFFUSE,
                                                D3DPOOL_MANAGED, &m_pUnitQuadVB, nullptr)) && m_pUnitQuadVB)
    {
        void* pData = nullptr;
        if (SUCCEEDED(m_pUnitQuadVB->Lock(0, sizeof(kQuadVerts), &pData, 0)) && pData)
        {
            std::memcpy(pData, kQuadVerts, sizeof(kQuadVerts));
            m_pUnitQuadVB->Unlock();
        }
        else
        {
            m_pUnitQuadVB->Release();
            m_pUnitQuadVB = nullptr;
        }
    }
}

bool DxDrawPrimitives::Initialize(const DrawResources* pResources)
{
    if (!m_pDevice || !pResources)
        return false;
    m_pResources = pResources;
    CacheEffectHandles();
    EnsureUnitQuadVB();
    if (!m_pLineSmoothDecl)
    {
        static const D3DVERTEXELEMENT9 decl[] = {
            { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
            { 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        m_pDevice->CreateVertexDeclaration(decl, &m_pLineSmoothDecl);
    }
    m_bInitialized = true;
    return true;
}

void DxDrawPrimitives::Shutdown()
{
    if (m_pUnitQuadVB)
    {
        m_pUnitQuadVB->Release();
        m_pUnitQuadVB = nullptr;
    }
    if (m_pLineSmoothDecl)
    {
        m_pLineSmoothDecl->Release();
        m_pLineSmoothDecl = nullptr;
    }
    m_pDevice            = nullptr;
    m_pResources         = nullptr;
    m_bInitialized       = false;
    m_inImage3DBatch     = false;
    m_inImage3DFastMode  = false;
    m_inSurface2DBatch   = false;
    m_surfaceTssMode     = 0;
}

void DxDrawPrimitives::Setup2DSpriteStates()
{
    if (!m_pDevice || !m_pResources)
        return;

    float w = (float)m_pResources->screenWidth;
    float h = (float)m_pResources->screenHeight;
    Setup2DSpriteStatesForSurface(w, h);
}

void DxDrawPrimitives::Setup2DSpriteStatesForSurface(float surfaceWidth, float surfaceHeight)
{
    if (!m_pDevice)
        return;

    float w = surfaceWidth;
    float h = surfaceHeight;
    if (w <= 0.0f || h <= 0.0f)
        return;

    D3DXMATRIX matWorld, matView, matProj;
    D3DXMatrixIdentity(&matWorld);
    D3DXMatrixIdentity(&matView);
    D3DXMatrixOrthoOffCenterLH(&matProj, 0.0f, w, h, 0.0f, 0.0f, 1.0f);
    m_pDevice->SetTransform(D3DTS_WORLD, &matWorld);
    m_pDevice->SetTransform(D3DTS_VIEW, &matView);
    m_pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_FOGENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
                              D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                              D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    m_pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
}

void DxDrawPrimitives::CreateScreenQuad(ScreenVertex* vertices, float x, float y, float width, float height, DWORD color)
{
    float left = x, right = x + width, top = y, bottom = y + height;
    vertices[0] = { left, top, 0.0f, color, 0.0f, 0.0f };
    vertices[1] = { left, bottom, 0.0f, color, 0.0f, 1.0f };
    vertices[2] = { right, top, 0.0f, color, 1.0f, 0.0f };
    vertices[3] = { left, bottom, 0.0f, color, 0.0f, 1.0f };
    vertices[4] = { right, bottom, 0.0f, color, 1.0f, 1.0f };
    vertices[5] = { right, top, 0.0f, color, 1.0f, 0.0f };
}

RenderStates DxDrawPrimitives::SaveRenderStates()
{
    RenderStates states = {};
    if (!m_pDevice)
        return states;

    m_pDevice->GetFVF(&states.fvf);
    m_pDevice->GetTexture(0, &states.texture);
    m_pDevice->GetVertexDeclaration(&states.vertexDecl);
    m_pDevice->GetSamplerState(0, D3DSAMP_ADDRESSU, &states.samplerStateU);
    m_pDevice->GetSamplerState(0, D3DSAMP_ADDRESSV, &states.samplerStateV);
    m_pDevice->GetSamplerState(0, D3DSAMP_MINFILTER, &states.samplerMinFilter);
    m_pDevice->GetSamplerState(0, D3DSAMP_MAGFILTER, &states.samplerMagFilter);
    m_pDevice->GetSamplerState(0, D3DSAMP_MIPFILTER, &states.samplerMipFilter);
    m_pDevice->GetVertexShader(&states.vertexShader);
    m_pDevice->GetPixelShader(&states.pixelShader);
    m_pDevice->GetTextureStageState(0, D3DTSS_COLOROP, &states.colorOp);
    m_pDevice->GetTextureStageState(0, D3DTSS_COLORARG1, &states.colorArg1);
    m_pDevice->GetTextureStageState(0, D3DTSS_COLORARG2, &states.colorArg2);
    m_pDevice->GetTextureStageState(0, D3DTSS_ALPHAOP, &states.alphaOp);
    m_pDevice->GetTextureStageState(0, D3DTSS_ALPHAARG1, &states.alphaArg1);
    m_pDevice->GetTextureStageState(0, D3DTSS_ALPHAARG2, &states.alphaArg2);
    m_pDevice->GetTextureStageState(1, D3DTSS_COLOROP, &states.colorOp1);
    m_pDevice->GetTextureStageState(1, D3DTSS_ALPHAOP, &states.alphaOp1);
    m_pDevice->GetRenderState(D3DRS_ALPHABLENDENABLE, &states.alphaBlendEnable);
    m_pDevice->GetRenderState(D3DRS_SRCBLEND, &states.srcBlend);
    m_pDevice->GetRenderState(D3DRS_DESTBLEND, &states.destBlend);
    m_pDevice->GetRenderState(D3DRS_ALPHATESTENABLE, &states.alphaTestEnable);
    m_pDevice->GetRenderState(D3DRS_ALPHAREF, &states.alphaRef);
    m_pDevice->GetRenderState(D3DRS_ALPHAFUNC, &states.alphaFunc);
    m_pDevice->GetRenderState(D3DRS_ZENABLE, &states.zEnable);
    m_pDevice->GetRenderState(D3DRS_ZWRITEENABLE, &states.zWriteEnable);
    m_pDevice->GetRenderState(D3DRS_LIGHTING, &states.lighting);
    m_pDevice->GetRenderState(D3DRS_CULLMODE, &states.cullMode);
    m_pDevice->GetRenderState(D3DRS_FOGENABLE, &states.fogEnable);
    m_pDevice->GetRenderState(D3DRS_STENCILENABLE, &states.stencilEnable);
    m_pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &states.scissorEnable);
    m_pDevice->GetRenderState(D3DRS_COLORWRITEENABLE, &states.colorWriteEnable);
    m_pDevice->GetRenderState(D3DRS_CLIPPING, &states.clipping);
    m_pDevice->GetScissorRect(&states.scissorRect);
    m_pDevice->GetTransform(D3DTS_WORLD, &states.worldMatrix);
    m_pDevice->GetTransform(D3DTS_VIEW, &states.viewMatrix);
    m_pDevice->GetTransform(D3DTS_PROJECTION, &states.projMatrix);
    return states;
}

void DxDrawPrimitives::RestoreRenderStates(const RenderStates& states)
{
    if (!m_pDevice)
        return;

    m_pDevice->SetVertexDeclaration(states.vertexDecl);
    m_pDevice->SetFVF(states.fvf);
    m_pDevice->SetTexture(0, states.texture);
    m_pDevice->SetSamplerState(0, D3DSAMP_ADDRESSU, states.samplerStateU);
    m_pDevice->SetSamplerState(0, D3DSAMP_ADDRESSV, states.samplerStateV);
    m_pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, states.samplerMinFilter);
    m_pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, states.samplerMagFilter);
    m_pDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, states.samplerMipFilter);
    m_pDevice->SetVertexShader(states.vertexShader);
    m_pDevice->SetPixelShader(states.pixelShader);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, states.colorOp);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, states.colorArg1);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, states.colorArg2);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, states.alphaOp);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, states.alphaArg1);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, states.alphaArg2);
    m_pDevice->SetTextureStageState(1, D3DTSS_COLOROP, states.colorOp1);
    m_pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, states.alphaOp1);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, states.alphaBlendEnable);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, states.srcBlend);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, states.destBlend);
    m_pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, states.alphaTestEnable);
    m_pDevice->SetRenderState(D3DRS_ALPHAREF, states.alphaRef);
    m_pDevice->SetRenderState(D3DRS_ALPHAFUNC, states.alphaFunc);
    m_pDevice->SetRenderState(D3DRS_ZENABLE, states.zEnable);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, states.zWriteEnable);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, states.lighting);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, states.cullMode);
    m_pDevice->SetRenderState(D3DRS_FOGENABLE, states.fogEnable);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, states.stencilEnable);
    m_pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, states.scissorEnable);
    m_pDevice->SetRenderState(D3DRS_COLORWRITEENABLE, states.colorWriteEnable);
    m_pDevice->SetRenderState(D3DRS_CLIPPING, states.clipping);
    m_pDevice->SetScissorRect(&states.scissorRect);
    m_pDevice->SetTransform(D3DTS_WORLD, &states.worldMatrix);
    m_pDevice->SetTransform(D3DTS_VIEW, &states.viewMatrix);
    m_pDevice->SetTransform(D3DTS_PROJECTION, &states.projMatrix);

    if (states.texture)
        states.texture->Release();
    if (states.vertexDecl)
        states.vertexDecl->Release();
    if (states.vertexShader)
        states.vertexShader->Release();
    if (states.pixelShader)
        states.pixelShader->Release();
}

void DxDrawPrimitives::EnsureSurfaceTssModulate()
{
    if (m_surfaceTssMode == 1 || !m_pDevice)
        return;
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    m_surfaceTssMode = 1;
}

void DxDrawPrimitives::EnsureSurfaceTssDiffuse()
{
    if (m_surfaceTssMode == 2 || !m_pDevice)
        return;
    m_pDevice->SetTexture(0, nullptr);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
    m_surfaceTssMode = 2;
}

void DxDrawPrimitives::BeginSurface2DBatch(float surfaceWidth, float surfaceHeight)
{
    if (!m_pDevice || surfaceWidth < 1.0f || surfaceHeight < 1.0f)
        return;
    Setup2DSpriteStatesForSurface(surfaceWidth, surfaceHeight);
    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
    m_pDevice->SetStreamSource(0, nullptr, 0, 0);
    m_pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    m_pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    m_indicatorBorderVerts.clear();
    m_indicatorFillVerts.clear();
    m_surfaceTssMode = 0;
    m_inSurface2DBatch = true;
}

void DxDrawPrimitives::FlushSurfaceIndicators()
{
    if (!m_pDevice)
        return;
    if (m_indicatorBorderVerts.empty() && m_indicatorFillVerts.empty())
        return;

    EnsureSurfaceTssDiffuse();
    if (!m_indicatorBorderVerts.empty())
    {
        const UINT tris = static_cast<UINT>(m_indicatorBorderVerts.size() / 3);
        m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, tris, m_indicatorBorderVerts.data(), sizeof(SimpleVertex));
        if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
        m_indicatorBorderVerts.clear();
    }
    if (!m_indicatorFillVerts.empty())
    {
        const UINT tris = static_cast<UINT>(m_indicatorFillVerts.size() / 3);
        m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, tris, m_indicatorFillVerts.data(), sizeof(SimpleVertex));
        if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
        m_indicatorFillVerts.clear();
    }
}

void DxDrawPrimitives::EndSurface2DBatch()
{
    FlushSurfaceIndicators();
    m_inSurface2DBatch = false;
    m_surfaceTssMode = 0;
}

void DxDrawPrimitives::dxDrawCircleShader(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, DWORD color, float alpha)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pTriangleEffect)
        return;
    if (!m_hTriTechCircle)
        CacheEffectHandles();

    DWORD finalColor = color;
    if (alpha < 1.0f)
    {
        BYTE alphaByte = (BYTE)(alpha * 255.0f);
        finalColor = (color & 0x00FFFFFF) | (alphaByte << 24);
    }

    ScreenVertex vertices[6];
    CreateScreenQuad(vertices, x, y, width, height, finalColor);

    Setup2DSpriteStates();

    float w = (float)m_pResources->screenWidth;
    float h = (float)m_pResources->screenHeight;
    D3DXMATRIX matWorldViewProj;
    D3DXMatrixOrthoOffCenterLH(&matWorldViewProj, 0.0f, w, h, 0.0f, 0.0f, 1.0f);

    LPD3DXEFFECT eff = m_pResources->pTriangleEffect;
    if (m_hTriWvp)
        eff->SetMatrix(m_hTriWvp, &matWorldViewProj);
    if (m_hTriRadarSize)
    {
        D3DXVECTOR4 sizeVec(width, height, 0.0f, 0.0f);
        eff->SetVector(m_hTriRadarSize, &sizeVec);
    }
    if (m_hTriCornerRad)
        eff->SetFloat(m_hTriCornerRad, RadarGeometry::GetCornerRadius(width, height));

    LPDIRECT3DTEXTURE9 textureToUse = texture ? texture : m_pResources->pCircleTexture;
    if (m_hTriTex && textureToUse)
        eff->SetTexture(m_hTriTex, textureToUse);

    D3DXHANDLE hTechnique = m_pResources->radarShapeCircle ? m_hTriTechCircle : m_hTriTechSimple;
    if (hTechnique)
    {
        eff->SetTechnique(hTechnique);
        UINT numPasses = 0;
        if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
        {
            for (UINT pass = 0; pass < numPasses; ++pass)
            {
                eff->BeginPass(pass);
                m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                m_pDevice->SetStreamSource(0, nullptr, 0, 0);
                m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex));
                if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
                eff->EndPass();
            }
            eff->End();
        }
    }
    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
}

void DxDrawPrimitives::dxDrawBorderShader(float x, float y, float width, float height, DWORD color, float alpha, float borderThicknessPixels)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pBorderEffect)
        return;
    if (!m_hBdrTechCircle)
        CacheEffectHandles();

    DWORD finalColor = color;
    if (alpha < 1.0f)
    {
        BYTE alphaByte = (BYTE)(alpha * 255.0f);
        finalColor = (color & 0x00FFFFFF) | (alphaByte << 24);
    }

    ScreenVertex vertices[6];
    CreateScreenQuad(vertices, x, y, width, height, finalColor);

    Setup2DSpriteStates();

    float w = (float)m_pResources->screenWidth;
    float h = (float)m_pResources->screenHeight;
    D3DXMATRIX matWorldViewProj;
    D3DXMatrixOrthoOffCenterLH(&matWorldViewProj, 0.0f, w, h, 0.0f, 0.0f, 1.0f);

    LPD3DXEFFECT eff = m_pResources->pBorderEffect;
    if (m_hBdrWvp)
        eff->SetMatrix(m_hBdrWvp, &matWorldViewProj);
    if (m_hBdrRadarSize)
    {
        D3DXVECTOR4 borderSizeVec(width, height, 0.0f, 0.0f);
        eff->SetVector(m_hBdrRadarSize, &borderSizeVec);
    }
    float thickness = borderThicknessPixels > 0.0f ? borderThicknessPixels : (width < height ? width : height) * 0.01f;
    if (m_hBdrThickness)
        eff->SetFloat(m_hBdrThickness, thickness);

    float innerW = width - 2.0f * thickness;
    float innerH = height - 2.0f * thickness;
    if (m_hBdrCornerRad)
        eff->SetFloat(m_hBdrCornerRad, RadarGeometry::GetCornerRadius(innerW, innerH));

    D3DXHANDLE hBorderTechnique = m_pResources->borderShapeCircle ? m_hBdrTechCircle : m_hBdrTechBorder;
    if (hBorderTechnique)
    {
        eff->SetTechnique(hBorderTechnique);
        UINT numPasses = 0;
        if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
        {
            for (UINT pass = 0; pass < numPasses; ++pass)
            {
                eff->BeginPass(pass);
                m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                m_pDevice->SetStreamSource(0, nullptr, 0, 0);
                m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex));
                if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
                eff->EndPass();
            }
            eff->End();
        }
    }
    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
}

void DxDrawPrimitives::dxDrawImage2D(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, DWORD color)
{
    if (!m_pDevice || !texture)
        return;

    Setup2DSpriteStates();

    m_pDevice->SetTexture(0, texture);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    m_pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    m_pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);

    ScreenVertex vertices[6];
    CreateScreenQuad(vertices, x, y, width, height, color);

    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex));
}

void DxDrawPrimitives::dxDrawImage2DRotated(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, float rotationAngle, DWORD color)
{
    if (!m_pDevice || !texture)
        return;

    Setup2DSpriteStates();

    m_pDevice->SetTexture(0, texture);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    m_pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    m_pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);

    float cx = x + width * 0.5f;
    float cy = y + height * 0.5f;
    float hw = width * 0.5f;
    float hh = height * 0.5f;
    float c = cosf(rotationAngle);
    float s = sinf(rotationAngle);

    ScreenVertex vertices[6] = {
        { cx + (-hw * c - (-hh) * s), cy + (-hw * s + (-hh) * c), 0.0f, color, 0.0f, 0.0f },
        { cx + (-hw * c - ( hh) * s), cy + (-hw * s + ( hh) * c), 0.0f, color, 0.0f, 1.0f },
        { cx + ( hw * c - (-hh) * s), cy + ( hw * s + (-hh) * c), 0.0f, color, 1.0f, 0.0f },
        { cx + (-hw * c - ( hh) * s), cy + (-hw * s + ( hh) * c), 0.0f, color, 0.0f, 1.0f },
        { cx + ( hw * c - ( hh) * s), cy + ( hw * s + ( hh) * c), 0.0f, color, 1.0f, 1.0f },
        { cx + ( hw * c - (-hh) * s), cy + ( hw * s + (-hh) * c), 0.0f, color, 1.0f, 0.0f }
    };

    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex));
}

void DxDrawPrimitives::dxDrawImage2DRotatedSurface(float x, float y, float width, float height,
                                                   LPDIRECT3DTEXTURE9 texture, float rotationAngle,
                                                   DWORD color, float surfaceWidth, float surfaceHeight)
{
    if (!m_pDevice || !texture || surfaceWidth < 1.0f || surfaceHeight < 1.0f)
        return;

    if (!m_inSurface2DBatch)
    {
        Setup2DSpriteStatesForSurface(surfaceWidth, surfaceHeight);
        m_pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        m_pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        m_surfaceTssMode = 0;
    }

    EnsureSurfaceTssModulate();
    m_pDevice->SetTexture(0, texture);

    float cx = x + width * 0.5f;
    float cy = y + height * 0.5f;
    float hw = width * 0.5f;
    float hh = height * 0.5f;
    float c = cosf(rotationAngle);
    float s = sinf(rotationAngle);

    ScreenVertex vertices[6] = {
        { cx + (-hw * c - (-hh) * s), cy + (-hw * s + (-hh) * c), 0.0f, color, 0.0f, 0.0f },
        { cx + (-hw * c - ( hh) * s), cy + (-hw * s + ( hh) * c), 0.0f, color, 0.0f, 1.0f },
        { cx + ( hw * c - (-hh) * s), cy + ( hw * s + (-hh) * c), 0.0f, color, 1.0f, 0.0f },
        { cx + (-hw * c - ( hh) * s), cy + (-hw * s + ( hh) * c), 0.0f, color, 0.0f, 1.0f },
        { cx + ( hw * c - ( hh) * s), cy + ( hw * s + ( hh) * c), 0.0f, color, 1.0f, 1.0f },
        { cx + ( hw * c - (-hh) * s), cy + ( hw * s + (-hh) * c), 0.0f, color, 1.0f, 0.0f }
    };

    m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex));
    if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
}

void DxDrawPrimitives::dxDrawGTAIndicatorBlipSurface(float screenX, float screenY, float size, DWORD color,
                                                     eHeightIndicatorType type, float surfaceWidth, float surfaceHeight)
{
    if (!m_pDevice || surfaceWidth < 1.0f || surfaceHeight < 1.0f)
        return;

    // Normalized triangle-list coordinates per shape (square expanded from 4-vert strip to 6-vert list)
    static const struct { float dx[6], dy[6]; int n; } shapes[] = {
        {{ -1,  1,  0,  0, 0, 0 }, { -1, -1,  1,  0, 0, 0 }, 3 },
        {{  0, -1,  1,  0, 0, 0 }, { -1,  1,  1,  0, 0, 0 }, 3 },
        {{ -1,  1, -1,  1, 1, -1 }, { -1, -1,  1, -1, 1,  1 }, 6 }
    };

    const float borderThickness = 2.0f;
    const BYTE alpha = (color >> 24) & 0xFF;
    const DWORD borderColor = tocolor(0, 0, 0, alpha);
    const auto& s = shapes[type];
    const float borderHalf = (size + borderThickness * 2.0f) * 0.5f;
    const float fillHalf = size * 0.5f;

    if (m_inSurface2DBatch)
    {
        for (int i = 0; i < s.n; ++i)
        {
            m_indicatorBorderVerts.push_back({ screenX + s.dx[i] * borderHalf, screenY + s.dy[i] * borderHalf, 0.0f, borderColor });
            m_indicatorFillVerts.push_back({ screenX + s.dx[i] * fillHalf,   screenY + s.dy[i] * fillHalf,   0.0f, color });
        }
        return;
    }

    Setup2DSpriteStatesForSurface(surfaceWidth, surfaceHeight);
    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
    m_surfaceTssMode = 0;
    EnsureSurfaceTssDiffuse();

    SimpleVertex v[6];
    for (int pass = 0; pass < 2; ++pass)
    {
        const float half = (pass == 0) ? borderHalf : fillHalf;
        const DWORD c = (pass == 0) ? borderColor : color;
        for (int i = 0; i < s.n; ++i)
            v[i] = { screenX + s.dx[i] * half, screenY + s.dy[i] * half, 0.0f, c };
        m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(s.n / 3), v, sizeof(SimpleVertex));
        if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
    }
}

void DxDrawPrimitives::dxDrawRectangle(float x, float y, float width, float height, DWORD color)
{
    if (!m_pDevice)
        return;

    Setup2DSpriteStates();

    m_pDevice->SetTexture(0, nullptr);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);

    struct SimpleVertex { float x, y, z; DWORD color; };
    float left = x, right = x + width, top = y, bottom = y + height;
    SimpleVertex vertices[6] = {
        { left, top, 0.0f, color },
        { left, bottom, 0.0f, color },
        { right, top, 0.0f, color },
        { left, bottom, 0.0f, color },
        { right, bottom, 0.0f, color },
        { right, top, 0.0f, color }
    };

    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
    m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(SimpleVertex));
}

void DxDrawPrimitives::dxDrawGTAIndicatorBlip(float screenX, float screenY, float size, DWORD color, eHeightIndicatorType type)
{
    if (!m_pDevice)
        return;

    struct SimpleVertex { float x, y, z; DWORD color; };
    static const struct { float dx[4], dy[4]; int n; D3DPRIMITIVETYPE prim; UINT count; } shapes[] = {
        {{ -1, 1, 0 }, { -1, -1, 1 }, 3, D3DPT_TRIANGLELIST, 1 },
        {{ 0, -1, 1 }, { -1, 1, 1 }, 3, D3DPT_TRIANGLELIST, 1 },
        {{ -1, 1, -1, 1 }, { -1, -1, 1, 1 }, 4, D3DPT_TRIANGLESTRIP, 2 }
    };

    Setup2DSpriteStates();
    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
    m_pDevice->SetTexture(0, nullptr);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    m_pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    m_pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);

    const float borderThickness = 2.0f;
    const BYTE alpha = (color >> 24) & 0xFF;
    const DWORD borderColor = tocolor(0, 0, 0, alpha);
    const auto& s = shapes[type];
    SimpleVertex v[4];

    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
    for (int pass = 0; pass < 2; pass++)
    {
        float halfSize = (pass == 0 ? size + borderThickness * 2.0f : size) * 0.5f;
        DWORD curColor = pass == 0 ? borderColor : color;
        for (int i = 0; i < s.n; i++)
        {
            v[i].x     = screenX + s.dx[i] * halfSize;
            v[i].y     = screenY + s.dy[i] * halfSize;
            v[i].z     = 0.0f;
            v[i].color = curColor;
        }
        m_pDevice->DrawPrimitiveUP(s.prim, s.count, v, sizeof(SimpleVertex));
    }
}

void DxDrawPrimitives::dxDrawGreenSquareFill(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, DWORD color, float fillLevel)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pGreenSquareEffect)
        return;

    float left = x, right = x + width, top = y, bottom = y + height;
    ScreenVertex vertices[6] = {
        { left, top, 0.0f, color, 0.0f, 0.0f },
        { left, bottom, 0.0f, color, 0.0f, 1.0f },
        { right, top, 0.0f, color, 1.0f, 0.0f },
        { left, bottom, 0.0f, color, 0.0f, 1.0f },
        { right, bottom, 0.0f, color, 1.0f, 1.0f },
        { right, top, 0.0f, color, 1.0f, 0.0f }
    };

    Setup2DSpriteStates();

    float w = (float)m_pResources->screenWidth;
    float h = (float)m_pResources->screenHeight;
    D3DXMATRIX matWorldViewProj;
    D3DXMatrixOrthoOffCenterLH(&matWorldViewProj, 0.0f, w, h, 0.0f, 0.0f, 1.0f);

    LPD3DXEFFECT eff = m_pResources->pGreenSquareEffect;
    if (m_hGreenWvp)
        eff->SetMatrix(m_hGreenWvp, &matWorldViewProj);
    if (m_hGreenFill)
        eff->SetFloat(m_hGreenFill, fillLevel);
    if (m_hGreenTex && texture)
        eff->SetTexture(m_hGreenTex, texture);

    if (m_hGreenTech)
    {
        eff->SetTechnique(m_hGreenTech);
        UINT numPasses = 0;
        if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
        {
            for (UINT pass = 0; pass < numPasses; ++pass)
            {
                eff->BeginPass(pass);
                m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                m_pDevice->SetStreamSource(0, nullptr, 0, 0);
                m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(ScreenVertex));
                if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
                eff->EndPass();
            }
            eff->End();
        }
    }

    if (m_hGreenTex)
        eff->SetTexture(m_hGreenTex, nullptr);
    m_pDevice->SetTexture(0, nullptr);
    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
}

void DxDrawPrimitives::BeginImage3DBatch(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                         float fov, float nearPlane, float farPlane)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pImage3DEffect)
        return;
    if (!m_hImg3dTech)
        CacheEffectHandles();
    if (!m_hImg3dTech)
        return;
    EnsureUnitQuadVB();

    float renderWidth  = (m_pResources->renderTargetWidth > 0)  ? (float)m_pResources->renderTargetWidth  : (float)m_pResources->screenWidth;
    float renderHeight = (m_pResources->renderTargetHeight > 0) ? (float)m_pResources->renderTargetHeight : (float)m_pResources->screenHeight;
    float projectionAspect = MathUtils::GetRadarProjectionAspect(!RadarConfig::GetRadar3D(), renderWidth, renderHeight);
    const bool flat2D = !RadarConfig::GetRadar3D();

    LPD3DXEFFECT eff = m_pResources->pImage3DEffect;

    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
                              D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                              D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_TEX1 | D3DFVF_DIFFUSE);

    m_batchElemSizeValid = false;
    if (m_hImg3dTechFast && m_hImg3dWvp && m_pUnitQuadVB)
    {
        D3DXMATRIX view, proj;
        MathUtils::BuildRadarViewProj(cameraPos, cameraRot, fov, nearPlane, farPlane,
                                      flat2D ? 1.0f : projectionAspect, flat2D, view, proj);
        D3DXMatrixMultiply(&m_cachedWorldViewProj, &view, &proj);
        eff->SetMatrix(m_hImg3dWvp, &m_cachedWorldViewProj);
        m_pDevice->SetStreamSource(0, m_pUnitQuadVB, 0, sizeof(Image3DVertex));
        eff->SetTechnique(m_hImg3dTechFast);
        m_inImage3DFastMode = true;
    }
    else
    {
        float res[2]    = { renderWidth, renderHeight };
        float camPos[3] = { cameraPos.x, cameraPos.y, cameraPos.z };
        float camRot[3] = { cameraRot.x, cameraRot.y, cameraRot.z };
        float clip[2]   = { nearPlane, farPlane };
        const float flat = flat2D ? 1.0f : 0.0f;
        if (m_hImg3dScrRes)     eff->SetFloatArray(m_hImg3dScrRes, res, 2);
        if (m_hImg3dCamPos)     eff->SetFloatArray(m_hImg3dCamPos, camPos, 3);
        if (m_hImg3dCamRot)     eff->SetFloatArray(m_hImg3dCamRot, camRot, 3);
        if (m_hImg3dFov)        eff->SetFloat(m_hImg3dFov, fov);
        if (m_hImg3dClip)       eff->SetFloatArray(m_hImg3dClip, clip, 2);
        if (m_hImg3dProjAspect) eff->SetFloat(m_hImg3dProjAspect, projectionAspect);
        if (m_hImg3dFlatProj)   eff->SetFloat(m_hImg3dFlatProj, flat);
        m_pDevice->SetStreamSource(0, nullptr, 0, 0);
        eff->SetTechnique(m_hImg3dTech);
        m_inImage3DFastMode = false;
    }

    UINT numPasses = 0;
    if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)) && numPasses > 0 && SUCCEEDED(eff->BeginPass(0)))
    {
        // Enable 8x anisotropic filtering for crisp oblique 3D perspective map rendering (zero FPS cost on modern GPUs)
        m_pDevice->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC);
        m_pDevice->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        m_pDevice->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
        m_pDevice->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, 8);
        m_inImage3DBatch = true;
    }
}

void DxDrawPrimitives::EndImage3DBatch()
{
    if (!m_inImage3DBatch)
        return;
    m_inImage3DBatch = false;
    m_inImage3DFastMode = false;
    if (m_pResources && m_pResources->pImage3DEffect)
    {
        m_pResources->pImage3DEffect->EndPass();
        m_pResources->pImage3DEffect->End();
    }
    if (m_pDevice)
    {
        m_pDevice->SetStreamSource(0, nullptr, 0, 0);
        m_pDevice->SetVertexShader(nullptr);
        m_pDevice->SetPixelShader(nullptr);
    }
}

void DxDrawPrimitives::BeginWorldQuadBatch(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                           float fov, float nearPlane, float farPlane, LPDIRECT3DTEXTURE9 texture)
{
    m_worldQuadVerts.clear();
    m_worldQuadTex = texture;
    if (!m_pDevice || !m_pResources || !m_pResources->pImage3DEffect)
        return;
    if (!m_hImg3dTechWorld)
        CacheEffectHandles();

    float renderWidth  = (m_pResources->renderTargetWidth > 0)  ? (float)m_pResources->renderTargetWidth  : (float)m_pResources->screenWidth;
    float renderHeight = (m_pResources->renderTargetHeight > 0) ? (float)m_pResources->renderTargetHeight : (float)m_pResources->screenHeight;
    const bool flat2D = !RadarConfig::GetRadar3D();
    float projectionAspect = flat2D ? 1.0f : MathUtils::GetRadarProjectionAspect(false, renderWidth, renderHeight);

    D3DXMATRIX view, proj;
    MathUtils::BuildRadarViewProj(cameraPos, cameraRot, fov, nearPlane, farPlane, projectionAspect, flat2D, view, proj);
    D3DXMatrixMultiply(&m_cachedWorldViewProj, &view, &proj);
}

void DxDrawPrimitives::PushWorldQuad(float cx, float cy, float cz, float width, float height, DWORD color)
{
    const float hw = width * 0.5f;
    const float hh = height * 0.5f;
    Image3DVertex v0 = { cx - hw, cy - hh, cz, color, 0.0f, 1.0f };
    Image3DVertex v1 = { cx - hw, cy + hh, cz, color, 0.0f, 0.0f };
    Image3DVertex v2 = { cx + hw, cy - hh, cz, color, 1.0f, 1.0f };
    Image3DVertex v3 = { cx + hw, cy + hh, cz, color, 1.0f, 0.0f };
    m_worldQuadVerts.push_back(v0);
    m_worldQuadVerts.push_back(v1);
    m_worldQuadVerts.push_back(v2);
    m_worldQuadVerts.push_back(v1);
    m_worldQuadVerts.push_back(v3);
    m_worldQuadVerts.push_back(v2);
}

void DxDrawPrimitives::EndWorldQuadBatch()
{
    if (m_worldQuadVerts.empty() || !m_pDevice || !m_pResources || !m_pResources->pImage3DEffect || !m_worldQuadTex || !m_hImg3dTechWorld)
    {
        m_worldQuadVerts.clear();
        return;
    }

    LPD3DXEFFECT eff = m_pResources->pImage3DEffect;
    if (m_hImg3dWvp)      eff->SetMatrix(m_hImg3dWvp, &m_cachedWorldViewProj);
    if (m_hImg3dTexColor) eff->SetTexture(m_hImg3dTexColor, m_worldQuadTex);

    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
                              D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                              D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
    m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_TEX1 | D3DFVF_DIFFUSE);
    m_pDevice->SetStreamSource(0, nullptr, 0, 0);

    eff->SetTechnique(m_hImg3dTechWorld);
    UINT numPasses = 0;
    if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
    {
        const UINT tris = static_cast<UINT>(m_worldQuadVerts.size() / 3);
        for (UINT pass = 0; pass < numPasses; ++pass)
        {
            if (SUCCEEDED(eff->BeginPass(pass)))
            {
                m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, tris, m_worldQuadVerts.data(), sizeof(Image3DVertex));
                if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
                eff->EndPass();
            }
        }
        eff->End();
    }

    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
    m_worldQuadVerts.clear();
}

void DxDrawPrimitives::dxDrawImage3D(const D3DXVECTOR3& elementPos, const D3DXVECTOR3& elementRot, const D3DXVECTOR2& elementSize,
                                     const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                     float fov, float nearPlane, float farPlane,
                                     LPDIRECT3DTEXTURE9 texture, DWORD color)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pImage3DEffect || !texture || !m_hImg3dTech)
        return;

    LPD3DXEFFECT eff = m_pResources->pImage3DEffect;
    float pos[3]  = { elementPos.x, elementPos.y, elementPos.z };
    float size[2] = { elementSize.x, elementSize.y };

    if (m_inImage3DBatch)
    {
        if (m_inImage3DFastMode)
        {
            if (m_hImg3dElemPos)  eff->SetFloatArray(m_hImg3dElemPos, pos, 3);
            if (m_hImg3dElemSize && (!m_batchElemSizeValid || m_batchElemSizeX != size[0] || m_batchElemSizeY != size[1]))
            {
                eff->SetFloatArray(m_hImg3dElemSize, size, 2);
                m_batchElemSizeX = size[0];
                m_batchElemSizeY = size[1];
                m_batchElemSizeValid = true;
            }
            if (m_hImg3dTexColor) eff->SetTexture(m_hImg3dTexColor, texture);
            eff->CommitChanges();
            m_pDevice->DrawPrimitive(D3DPT_TRIANGLELIST, 0, 2);
            if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
            return;
        }
    }

    float renderWidth  = (m_pResources->renderTargetWidth > 0)  ? (float)m_pResources->renderTargetWidth  : (float)m_pResources->screenWidth;
    float renderHeight = (m_pResources->renderTargetHeight > 0) ? (float)m_pResources->renderTargetHeight : (float)m_pResources->screenHeight;

    Image3DVertex vertices[6] = {
        { 0.0f, 0.0f, 0.0f, color, 0.0f, 0.0f },
        { 0.0f, renderHeight, 0.0f, color, 0.0f, 1.0f },
        { renderWidth, 0.0f, 0.0f, color, 1.0f, 0.0f },
        { 0.0f, renderHeight, 0.0f, color, 0.0f, 1.0f },
        { renderWidth, renderHeight, 0.0f, color, 1.0f, 1.0f },
        { renderWidth, 0.0f, 0.0f, color, 1.0f, 0.0f }
    };

    float rot[3]  = { elementRot.x, elementRot.y, elementRot.z };
    if (m_hImg3dElemPos)  eff->SetFloatArray(m_hImg3dElemPos, pos, 3);
    if (m_hImg3dElemRot)  eff->SetFloatArray(m_hImg3dElemRot, rot, 3);
    if (m_hImg3dElemSize) eff->SetFloatArray(m_hImg3dElemSize, size, 2);
    if (m_hImg3dTexColor) eff->SetTexture(m_hImg3dTexColor, texture);

    if (m_inImage3DBatch)
    {
        eff->CommitChanges();
        m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(Image3DVertex));
        if (MinimapPerfLog::s_enabled) MinimapPerfLog::g_acc.totalDIPs++;
        return;
    }

    float res[2]    = { renderWidth, renderHeight };
    float camPos[3] = { cameraPos.x, cameraPos.y, cameraPos.z };
    float camRot[3] = { cameraRot.x, cameraRot.y, cameraRot.z };
    float clip[2]   = { nearPlane, farPlane };
    float projectionAspect = MathUtils::GetRadarProjectionAspect(!RadarConfig::GetRadar3D(), renderWidth, renderHeight);
    const float flat = RadarConfig::GetRadar3D() ? 0.0f : 1.0f;

    if (m_hImg3dScrRes)     eff->SetFloatArray(m_hImg3dScrRes, res, 2);
    if (m_hImg3dCamPos)     eff->SetFloatArray(m_hImg3dCamPos, camPos, 3);
    if (m_hImg3dCamRot)     eff->SetFloatArray(m_hImg3dCamRot, camRot, 3);
    if (m_hImg3dFov)        eff->SetFloat(m_hImg3dFov, fov);
    if (m_hImg3dClip)       eff->SetFloatArray(m_hImg3dClip, clip, 2);
    if (m_hImg3dProjAspect) eff->SetFloat(m_hImg3dProjAspect, projectionAspect);
    if (m_hImg3dFlatProj)   eff->SetFloat(m_hImg3dFlatProj, flat);

    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
                              D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                              D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);

    eff->SetTechnique(m_hImg3dTech);
    UINT numPasses = 0;
    if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
    {
        for (UINT pass = 0; pass < numPasses; ++pass)
        {
            if (FAILED(eff->BeginPass(pass)))
                continue;
            m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_TEX1 | D3DFVF_DIFFUSE);
            m_pDevice->SetStreamSource(0, nullptr, 0, 0);
            m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, vertices, sizeof(Image3DVertex));
            eff->EndPass();
        }
        eff->End();
    }

    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
}

void DxDrawPrimitives::dxDrawText(const char* text, float x, float y, float sx, float sy, float rotation, DWORD color)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pFont || !text)
        return;

    RECT rect = { (LONG)x, (LONG)y, (LONG)(x + sx), (LONG)(y + sy) };
    UINT format = DT_LEFT | DT_TOP | DT_NOCLIP;

    if (rotation != 0.0f && m_pResources->pFontSprite)
    {
        D3DXVECTOR2 center((x + sx) * 0.5f, (y + sy) * 0.5f);
        D3DXVECTOR2 scale(1.0f, 1.0f);
        D3DXVECTOR2 trans(0.0f, 0.0f);
        D3DXMATRIX mat;
        D3DXMatrixTransformation2D(&mat, &center, 0.0f, &scale, &center, rotation, &trans);
        if (SUCCEEDED(m_pResources->pFontSprite->Begin(D3DXSPRITE_ALPHABLEND)))
        {
            m_pResources->pFontSprite->SetTransform(&mat);
            m_pResources->pFont->DrawTextA(m_pResources->pFontSprite, text, -1, &rect, format, color);
            m_pResources->pFontSprite->End();
        }
    }
    else
    {
        m_pResources->pFont->DrawTextA(nullptr, text, -1, &rect, format, color);
    }
}

static void BuildRadarViewProjMatrix(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
    float fov, float nearPlane, float farPlane, float aspect,
    D3DXMATRIX& outView, D3DXMATRIX& outProj)
{
    const bool flat2D = !RadarConfig::GetRadar3D();
    float useAspect = aspect;
    if (flat2D)
        useAspect = 1.0f;
    MathUtils::BuildRadarViewProj(cameraPos, cameraRot, fov, nearPlane, farPlane, useAspect, flat2D, outView, outProj);
}

void DxDrawPrimitives::dxDrawRoute3D(const std::vector<RoutePoint3D>& route, const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                     float fov, float nearPlane, float farPlane, float aspect, float lineWidth,
                                     float cullCenterX, float cullCenterY, float cullRadius)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pLineSmoothEffect || route.size() < 2)
        return;
    if (!m_hLineSmoothTech)
        CacheEffectHandles();
    if (!m_hLineSmoothTech)
        return;

    const size_t numSegments = route.size() - 1;
    const float halfWidth = lineWidth * 0.5f;
    const float circleRadius = halfWidth * 0.9f;
    constexpr int circleSegments = 8;

    // Precompute 8-segment unit circle offsets once
    static float s_cos[circleSegments + 1];
    static float s_sin[circleSegments + 1];
    static bool s_circleInit = false;
    if (!s_circleInit)
    {
        for (int j = 0; j <= circleSegments; ++j)
        {
            float a = (float)j / (float)circleSegments * 2.0f * D3DX_PI;
            s_cos[j] = cosf(a);
            s_sin[j] = sinf(a);
        }
        s_circleInit = true;
    }

    const bool useCull = (cullRadius > 0.0f);
    const float cullMinX = cullCenterX - cullRadius;
    const float cullMaxX = cullCenterX + cullRadius;
    const float cullMinY = cullCenterY - cullRadius;
    const float cullMaxY = cullCenterY + cullRadius;

    m_routeVerts.clear();
    const size_t estSegs = useCull ? (std::min)(numSegments, size_t(64)) : numSegments;
    m_routeVerts.reserve(estSegs * (circleSegments * 3 + 6));

    bool hasPrevSeg = false;
    size_t prevEndIdx = 0;
    float prevDx = 0.0f;
    float prevDy = 0.0f;

    for (size_t i = 0; i < numSegments; ++i)
    {
        const float sx = route[i].x, sy = route[i].y, sz = route[i].z;
        const float ex = route[i + 1].x, ey = route[i + 1].y, ez = route[i + 1].z;

        if (useCull)
        {
            const float segMinX = (sx < ex) ? sx : ex;
            const float segMaxX = (sx > ex) ? sx : ex;
            if (segMaxX < cullMinX || segMinX > cullMaxX)
                continue;
            const float segMinY = (sy < ey) ? sy : ey;
            const float segMaxY = (sy > ey) ? sy : ey;
            if (segMaxY < cullMinY || segMinY > cullMaxY)
                continue;
        }

        float dx = ex - sx;
        float dy = ey - sy;
        const float length2D = sqrtf(dx * dx + dy * dy);
        if (length2D < 0.001f)
            continue;

        const float invLen = 1.0f / length2D;
        dx *= invLen;
        dy *= invLen;

        const DWORD cStart = (route[i].color & 0x00FFFFFF) | 0xFF000000;
        const DWORD cEnd = (route[i + 1].color & 0x00FFFFFF) | 0xFF000000;

        // Round joint cap only when segment turns (> ~5 deg) or begins a visible chain
        if (!hasPrevSeg || prevEndIdx != i || (dx * prevDx + dy * prevDy) < 0.995f)
        {
            for (int j = 0; j < circleSegments; ++j)
            {
                m_routeVerts.push_back({ sx, sy, sz, cStart, 0.5f, 0.0f });
                m_routeVerts.push_back({ sx + s_cos[j] * circleRadius,     sy + s_sin[j] * circleRadius,     sz, cStart, 0.5f, 1.0f });
                m_routeVerts.push_back({ sx + s_cos[j + 1] * circleRadius, sy + s_sin[j + 1] * circleRadius, sz, cStart, 0.5f, 1.0f });
            }
        }
        hasPrevSeg = true;
        prevEndIdx = i + 1;
        prevDx = dx;
        prevDy = dy;

        const float perpX = -dy * halfWidth;
        const float perpY = dx * halfWidth;

        LineSmoothVertex v1 = { sx - perpX, sy - perpY, sz, cStart, 0.0f, -1.0f };
        LineSmoothVertex v2 = { sx + perpX, sy + perpY, sz, cStart, 0.0f,  1.0f };
        LineSmoothVertex v3 = { ex - perpX, ey - perpY, ez, cEnd,   1.0f, -1.0f };
        LineSmoothVertex v4 = { ex + perpX, ey + perpY, ez, cEnd,   1.0f,  1.0f };

        m_routeVerts.push_back(v1);
        m_routeVerts.push_back(v2);
        m_routeVerts.push_back(v3);
        m_routeVerts.push_back(v2);
        m_routeVerts.push_back(v4);
        m_routeVerts.push_back(v3);
    }

    if (m_routeVerts.empty())
        return;

    D3DXMATRIX view, proj;
    BuildRadarViewProjMatrix(cameraPos, cameraRot, fov, nearPlane, farPlane, aspect, view, proj);

    D3DXMATRIX worldViewProj;
    D3DXMatrixMultiply(&worldViewProj, &view, &proj);

    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    m_pDevice->SetTexture(0, nullptr);

    LPD3DXEFFECT eff = m_pResources->pLineSmoothEffect;
    if (m_hLineSmoothWvp)
        eff->SetMatrix(m_hLineSmoothWvp, &worldViewProj);

    if (m_pLineSmoothDecl)
        m_pDevice->SetVertexDeclaration(m_pLineSmoothDecl);
    m_pDevice->SetStreamSource(0, nullptr, 0, 0);

    if (SUCCEEDED(eff->SetTechnique(m_hLineSmoothTech)))
    {
        UINT numPasses = 0;
        if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
        {
            const UINT triCount = static_cast<UINT>(m_routeVerts.size() / 3);
            for (UINT pass = 0; pass < numPasses; ++pass)
            {
                if (SUCCEEDED(eff->BeginPass(pass)))
                {
                    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
                    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
                    m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, triCount, m_routeVerts.data(), sizeof(LineSmoothVertex));
                    eff->EndPass();
                }
            }
            eff->End();
        }
    }

    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
}

void DxDrawPrimitives::dxDrawLine3D(const D3DXVECTOR3& start, const D3DXVECTOR3& end, float width, DWORD color,
                                    const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                    float fov, float nearPlane, float farPlane, float aspect)
{
    if (!m_pDevice || !m_pResources || !m_pResources->pLineEffect || !m_hLineTech)
        return;

    D3DXVECTOR3 dir = end - start;
    float length = D3DXVec3Length(&dir);
    if (length < 0.01f)
        return;

    D3DXMATRIX view, proj;
    BuildRadarViewProjMatrix(cameraPos, cameraRot, fov, nearPlane, farPlane, aspect, view, proj);

    float cp = cosf(cameraRot.x);
    float sp = sinf(cameraRot.x);
    float cy = cosf(cameraRot.z);
    float sy = sinf(cameraRot.z);
    D3DXMATRIX camWorld;
    camWorld._11 = cy; camWorld._12 = sy; camWorld._13 = 0.0f; camWorld._14 = 0.0f;
    camWorld._21 = -cp * sy; camWorld._22 = cy * cp; camWorld._23 = sp; camWorld._24 = 0.0f;
    camWorld._31 = sy * sp; camWorld._32 = -cy * sp; camWorld._33 = cp; camWorld._34 = 0.0f;
    camWorld._41 = cameraPos.x; camWorld._42 = cameraPos.y; camWorld._43 = cameraPos.z; camWorld._44 = 1.0f;

    D3DXVECTOR3 forwardVec(camWorld._21, camWorld._22, camWorld._23);
    D3DXVECTOR3 xaxis;
    D3DXVECTOR3 downVec(0.0f, 0.0f, -1.0f);
    float dotProduct = D3DXVec3Dot(&downVec, &forwardVec);
    if (dotProduct > 1.0f) dotProduct = 1.0f;
    if (dotProduct < -1.0f) dotProduct = -1.0f;
    float rotOff = 600.0f * acosf(dotProduct) / (0.5f * D3DX_PI);
    D3DXVECTOR3 offX(camWorld._11 + camWorld._21 - rotOff * camWorld._31,
        camWorld._12 + camWorld._22 - rotOff * camWorld._32,
        camWorld._13 + camWorld._23 - rotOff * camWorld._33);
    D3DXVECTOR3 zaxis = forwardVec;
    D3DXVec3Normalize(&zaxis, &zaxis);
    D3DXVECTOR3 upVec(camWorld._31, camWorld._32, camWorld._33);
    D3DXVECTOR3 negUpVec(-upVec.x, -upVec.y, -upVec.z);
    D3DXVec3Cross(&xaxis, &negUpVec, &zaxis);
    D3DXVec3Normalize(&xaxis, &xaxis);

    D3DXVECTOR3 lineDir = dir;
    D3DXVec3Normalize(&lineDir, &lineDir);
    D3DXVECTOR3 perpDir;
    D3DXVec3Cross(&perpDir, &lineDir, &forwardVec);
    float perpLen = D3DXVec3Length(&perpDir);
    if (perpLen < 0.01f)
        perpDir = xaxis;
    else
        D3DXVec3Normalize(&perpDir, &perpDir);

    D3DXVECTOR3 halfWidthVec = perpDir * (width * 0.5f);

    struct LineVertex { float x, y, z; DWORD color; };
    LineVertex vertices[4] = {
        { start.x + halfWidthVec.x, start.y + halfWidthVec.y, start.z + halfWidthVec.z, color },
        { start.x - halfWidthVec.x, start.y - halfWidthVec.y, start.z - halfWidthVec.z, color },
        { end.x + halfWidthVec.x, end.y + halfWidthVec.y, end.z + halfWidthVec.z, color },
        { end.x - halfWidthVec.x, end.y - halfWidthVec.y, end.z - halfWidthVec.z, color }
    };

    D3DXMATRIX worldViewProj;
    D3DXMatrixMultiply(&worldViewProj, &view, &proj);

    m_pDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    m_pDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    m_pDevice->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    m_pDevice->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    m_pDevice->SetRenderState(D3DRS_LIGHTING, FALSE);
    m_pDevice->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    m_pDevice->SetRenderState(D3DRS_STENCILENABLE, FALSE);

    LPD3DXEFFECT eff = m_pResources->pLineEffect;
    if (m_hLineWvp)
        eff->SetMatrix(m_hLineWvp, &worldViewProj);
    eff->SetTechnique(m_hLineTech);
    UINT numPasses = 0;
    if (SUCCEEDED(eff->Begin(&numPasses, D3DXFX_DONOTSAVESTATE)))
    {
        for (UINT pass = 0; pass < numPasses; ++pass)
        {
            eff->BeginPass(pass);
            m_pDevice->SetFVF(D3DFVF_XYZ | D3DFVF_DIFFUSE);
            m_pDevice->SetStreamSource(0, nullptr, 0, 0);
            m_pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(LineVertex));
            eff->EndPass();
        }
        eff->End();
    }

    m_pDevice->SetVertexShader(nullptr);
    m_pDevice->SetPixelShader(nullptr);
}
