/*****************************************************************************
 *
 *  PROJECT:     The-Definitive-UI
 *  FILE:        source/Radar/render/draw/DxDrawPrimitives.h
 *  PURPOSE:     D3D9 primitives with full render-state save / restore
 *
 *****************************************************************************/

#pragma once

#include <d3d9.h>
#include <d3dx9.h>
#include <vector>
#include "RadarTypes.h"
#include "BlipTypes.h"
#include "DrawResources.h"

// Route point in radar 3D space (x+3000, y-3000, z)
struct RoutePoint3D
{
    float x, y, z;
    DWORD color;
};

class DxDrawPrimitives
{
public:
    DxDrawPrimitives(LPDIRECT3DDEVICE9 pDevice);
    ~DxDrawPrimitives();

    bool Initialize();
    bool Initialize(const DrawResources* pResources);
    void Shutdown();

    void dxDrawCircleShader(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture = nullptr, DWORD color = 0xFFFFFFFF, float alpha = 1.0f);
    void dxDrawBorderShader(float x, float y, float width, float height, DWORD color = 0xFFFFFFFF, float alpha = 1.0f, float borderThicknessPixels = 0.0f);
    void dxDrawGreenSquareFill(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, DWORD color, float fillLevel);
    void dxDrawImage2D(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, DWORD color = 0xFFFFFFFF);
    void dxDrawImage2DRotated(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture, float rotationAngle, DWORD color = 0xFFFFFFFF);
    // Draw in pixel space of an offscreen surface (e.g. radar blip RT).
    void dxDrawImage2DRotatedSurface(float x, float y, float width, float height, LPDIRECT3DTEXTURE9 texture,
                                   float rotationAngle, DWORD color, float surfaceWidth, float surfaceHeight);
    void dxDrawGTAIndicatorBlipSurface(float x, float y, float size, DWORD color, eHeightIndicatorType type,
                                       float surfaceWidth, float surfaceHeight);
    void dxDrawRectangle(float x, float y, float width, float height, DWORD color = 0xFFFFFFFF);
    void dxDrawGTAIndicatorBlip(float screenX, float screenY, float size, DWORD color, eHeightIndicatorType type);
    void dxDrawImage3D(const D3DXVECTOR3& elementPos, const D3DXVECTOR3& elementRot, const D3DXVECTOR2& elementSize,
                       const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                       float fov, float nearPlane, float farPlane,
                       LPDIRECT3DTEXTURE9 texture, DWORD color = 0xFFFFFFFF);
    void dxDrawText(const char* text, float x, float y, float sx, float sy, float rotation, DWORD color);
    void dxDrawRoute3D(const std::vector<RoutePoint3D>& route, const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                       float fov, float nearPlane, float farPlane, float aspect, float lineWidth,
                       float cullCenterX = 0.0f, float cullCenterY = 0.0f, float cullRadius = 0.0f);
    void dxDrawLine3D(const D3DXVECTOR3& start, const D3DXVECTOR3& end, float width, DWORD color,
                      const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                      float fov, float nearPlane, float farPlane, float aspect);

    void Setup2DSpriteStates();
    void Setup2DSpriteStatesForSurface(float surfaceWidth, float surfaceHeight);
    void BeginImage3DBatch(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                           float fov, float nearPlane, float farPlane);
    void EndImage3DBatch();
    void BeginWorldQuadBatch(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                             float fov, float nearPlane, float farPlane, LPDIRECT3DTEXTURE9 texture);
    void PushWorldQuad(float cx, float cy, float cz, float width, float height, DWORD color);
    void EndWorldQuadBatch();
    void BeginSurface2DBatch(float surfaceWidth, float surfaceHeight);
    void FlushSurfaceIndicators();
    void EndSurface2DBatch();
    void CreateScreenQuad(ScreenVertex* vertices, float x, float y, float width, float height, DWORD color);
    RenderStates SaveRenderStates();
    void         RestoreRenderStates(const RenderStates& states);

    LPDIRECT3DDEVICE9 GetDevice() const { return m_pDevice; }

private:
    void CacheEffectHandles();
    void EnsureUnitQuadVB();
    void EnsureSurfaceTssModulate();
    void EnsureSurfaceTssDiffuse();

    struct LineSmoothVertex
    {
        float x, y, z;
        DWORD color;
        float u, v;
    };

    struct Image3DVertex
    {
        float x, y, z;
        DWORD color;
        float u, v;
    };

    struct SimpleVertex
    {
        float x, y, z;
        DWORD color;
    };

    LPDIRECT3DDEVICE9             m_pDevice;
    const DrawResources*          m_pResources;
    bool                          m_bInitialized;
    bool                          m_inImage3DBatch;
    bool                          m_inImage3DFastMode;
    bool                          m_batchElemSizeValid = false;
    float                         m_batchElemSizeX = 0.0f;
    float                         m_batchElemSizeY = 0.0f;
    bool                          m_inSurface2DBatch;
    int                           m_surfaceTssMode; // 0 = unset, 1 = modulate(tex), 2 = diffuse(no tex)
    LPDIRECT3DVERTEXDECLARATION9  m_pLineSmoothDecl;
    LPDIRECT3DVERTEXBUFFER9       m_pUnitQuadVB;
    std::vector<LineSmoothVertex> m_routeVerts;
    std::vector<Image3DVertex>    m_worldQuadVerts;
    std::vector<SimpleVertex>     m_indicatorBorderVerts;
    std::vector<SimpleVertex>     m_indicatorFillVerts;
    LPDIRECT3DTEXTURE9            m_worldQuadTex = nullptr;
    D3DXMATRIX                    m_cachedWorldViewProj{};

    // Cached D3DXHANDLEs (populated once in Initialize)
    D3DXHANDLE m_hTriWvp = nullptr, m_hTriRadarSize = nullptr, m_hTriCornerRad = nullptr, m_hTriTex = nullptr;
    D3DXHANDLE m_hTriTechCircle = nullptr, m_hTriTechSimple = nullptr;

    D3DXHANDLE m_hBdrWvp = nullptr, m_hBdrRadarSize = nullptr, m_hBdrCornerRad = nullptr, m_hBdrThickness = nullptr, m_hBdrColor = nullptr;
    D3DXHANDLE m_hBdrTechCircle = nullptr, m_hBdrTechBorder = nullptr;

    D3DXHANDLE m_hImg3dElemPos = nullptr, m_hImg3dElemRot = nullptr, m_hImg3dElemSize = nullptr, m_hImg3dScrRes = nullptr;
    D3DXHANDLE m_hImg3dCamPos = nullptr, m_hImg3dCamRot = nullptr, m_hImg3dFov = nullptr, m_hImg3dClip = nullptr;
    D3DXHANDLE m_hImg3dProjAspect = nullptr, m_hImg3dFlatProj = nullptr, m_hImg3dTexColor = nullptr;
    D3DXHANDLE m_hImg3dWvp = nullptr, m_hImg3dTech = nullptr, m_hImg3dTechFast = nullptr, m_hImg3dTechWorld = nullptr;

    D3DXHANDLE m_hGreenWvp = nullptr, m_hGreenTex = nullptr, m_hGreenFill = nullptr, m_hGreenTech = nullptr;
    D3DXHANDLE m_hLineSmoothWvp = nullptr, m_hLineSmoothTech = nullptr;
    D3DXHANDLE m_hLineWvp = nullptr, m_hLineTex = nullptr, m_hLineTech = nullptr;
};
