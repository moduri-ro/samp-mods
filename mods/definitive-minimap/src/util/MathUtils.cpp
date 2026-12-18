/*****************************************************************************
 *
 *  PROJECT:     The-Definitive-UI
 *  FILE:        source/Utils/MathUtils.cpp
 *  PURPOSE:     Vector math, world-to-screen projection and distances
 *
 *****************************************************************************/

#include "MathUtils.h"
#include "Config.h"
#include "RenderWare.h"
#include <d3dx9.h>
#include <cmath>
#include <cfloat>

void MathUtils::BuildRadarViewProj(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                   float fov, float nearPlane, float farPlane, float aspect, bool flat2D,
                                   D3DXMATRIX& outView, D3DXMATRIX& outProj)
{
    struct ViewProjCache
    {
        bool valid = false;
        D3DXVECTOR3 pos{};
        D3DXVECTOR3 rot{};
        float fov = 0.0f, nearP = 0.0f, farP = 0.0f, aspect = 0.0f;
        bool flat2D = false;
        D3DXMATRIX view{};
        D3DXMATRIX proj{};
    };
    static ViewProjCache s_cache;
    if (s_cache.valid
        && s_cache.flat2D == flat2D
        && s_cache.fov == fov && s_cache.nearP == nearPlane && s_cache.farP == farPlane && s_cache.aspect == aspect
        && s_cache.pos.x == cameraPos.x && s_cache.pos.y == cameraPos.y && s_cache.pos.z == cameraPos.z
        && s_cache.rot.x == cameraRot.x && s_cache.rot.y == cameraRot.y && s_cache.rot.z == cameraRot.z)
    {
        outView = s_cache.view;
        outProj = s_cache.proj;
        return;
    }

    D3DXVECTOR3 xaxis, yaxis, zaxis, viewPos;

    if (flat2D)
    {
        // True top-down like skynet174/2D-RADAR-GTASA — no trilogy rotOff look-ahead.
        // Eye directly above player; map rotates with yaw only.
        const float yaw = cameraRot.z;
        const float sy = sinf(yaw);
        const float cy = cosf(yaw);
        viewPos = cameraPos;
        zaxis = D3DXVECTOR3(0.0f, 0.0f, -1.0f);
        D3DXVECTOR3 up(-sy, cy, 0.0f);
        D3DXVECTOR3 negUp(-up.x, -up.y, -up.z);
        D3DXVec3Cross(&xaxis, &negUp, &zaxis);
        D3DXVec3Normalize(&xaxis, &xaxis);
        D3DXVec3Cross(&yaxis, &xaxis, &zaxis);
    }
    else
    {
        const float pitch = cameraRot.x;
        const float yaw = cameraRot.z;
        const float cp = cosf(pitch);
        const float sp = sinf(pitch);
        const float cy = cosf(yaw);
        const float sy = sinf(yaw);

        D3DXMATRIX camWorld;
        camWorld._11 = cy; camWorld._12 = sy; camWorld._13 = 0.0f; camWorld._14 = 0.0f;
        camWorld._21 = -cp * sy; camWorld._22 = cy * cp; camWorld._23 = sp; camWorld._24 = 0.0f;
        camWorld._31 = sy * sp; camWorld._32 = -cy * sp; camWorld._33 = cp; camWorld._34 = 0.0f;
        camWorld._41 = cameraPos.x; camWorld._42 = cameraPos.y; camWorld._43 = cameraPos.z; camWorld._44 = 1.0f;

        D3DXVECTOR3 forwardVec(camWorld._21, camWorld._22, camWorld._23);
        D3DXVECTOR3 downVec(0.0f, 0.0f, -1.0f);
        float dotProduct = D3DXVec3Dot(&downVec, &forwardVec);
        if (dotProduct > 1.0f) dotProduct = 1.0f;
        if (dotProduct < -1.0f) dotProduct = -1.0f;
        const float rotOff = 600.0f * acosf(dotProduct) / (0.5f * D3DX_PI);

        D3DXVECTOR3 offX(
            camWorld._11 + camWorld._21 - rotOff * camWorld._31,
            camWorld._12 + camWorld._22 - rotOff * camWorld._32,
            camWorld._13 + camWorld._23 - rotOff * camWorld._33
        );

        viewPos = D3DXVECTOR3(camWorld._41 + offX.x, camWorld._42 + offX.y, camWorld._43 + offX.z);
        zaxis = forwardVec;
        D3DXVec3Normalize(&zaxis, &zaxis);

        D3DXVECTOR3 upVec(camWorld._31, camWorld._32, camWorld._33);
        D3DXVECTOR3 negUpVec(-upVec.x, -upVec.y, -upVec.z);
        D3DXVec3Cross(&xaxis, &negUpVec, &zaxis);
        D3DXVec3Normalize(&xaxis, &xaxis);
        D3DXVec3Cross(&yaxis, &xaxis, &zaxis);
    }

    outView._11 = xaxis.x; outView._12 = yaxis.x; outView._13 = zaxis.x; outView._14 = 0.0f;
    outView._21 = xaxis.y; outView._22 = yaxis.y; outView._23 = zaxis.y; outView._24 = 0.0f;
    outView._31 = xaxis.z; outView._32 = yaxis.z; outView._33 = zaxis.z; outView._34 = 0.0f;
    outView._41 = -D3DXVec3Dot(&xaxis, &viewPos);
    outView._42 = -D3DXVec3Dot(&yaxis, &viewPos);
    outView._43 = -D3DXVec3Dot(&zaxis, &viewPos);
    outView._44 = 1.0f;

    const float useAspect = (aspect > 0.0f) ? aspect : 1.0f;
    const float w = 1.0f / tanf(fov * 0.5f);
    const float h = w / useAspect;
    const float Q = farPlane / (farPlane - nearPlane);
    D3DXMatrixIdentity(&outProj);
    outProj._11 = w;
    outProj._22 = h;
    outProj._33 = Q;
    outProj._34 = 1.0f;
    outProj._43 = -Q * nearPlane;
    outProj._44 = 0.0f;

    s_cache.valid  = true;
    s_cache.pos    = cameraPos;
    s_cache.rot    = cameraRot;
    s_cache.fov    = fov;
    s_cache.nearP  = nearPlane;
    s_cache.farP   = farPlane;
    s_cache.aspect = aspect;
    s_cache.flat2D = flat2D;
    s_cache.view   = outView;
    s_cache.proj   = outProj;
}

bool MathUtils::WorldToScreen(const D3DXVECTOR3& worldPos,
                              const D3DXVECTOR3& cameraPos,
                              const D3DXVECTOR3& cameraRot,
                              float fov,
                              float nearPlane,
                              float farPlane,
                              float screenWidth,
                              float screenHeight,
                              float& screenX,
                              float& screenY,
                              float projectionAspect,
                              bool clipDepth)
{
    const bool flat2D = !RadarConfig::GetRadar3D();
    float aspect = (projectionAspect > 0.0f) ? projectionAspect
        : (flat2D ? 1.0f : (screenHeight / screenWidth));

    D3DXMATRIX view, proj;
    BuildRadarViewProj(cameraPos, cameraRot, fov, nearPlane, farPlane, aspect, flat2D, view, proj);

    D3DXVECTOR4 worldPos4(worldPos.x, worldPos.y, worldPos.z, 1.0f);
    D3DXVECTOR4 viewPos4, clipPos4;

    D3DXVec4Transform(&viewPos4, &worldPos4, &view);
    D3DXVec4Transform(&clipPos4, &viewPos4, &proj);

    if (clipPos4.w <= 0.0f)
        return false;
    if (clipDepth && (clipPos4.z < 0.0f || clipPos4.z > clipPos4.w))
        return false;

    float invW = 1.0f / clipPos4.w;
    float ndcX = clipPos4.x * invW;
    float ndcY = clipPos4.y * invW;

    screenX = (ndcX + 1.0f) * 0.5f * screenWidth;
    screenY = (1.0f - ndcY) * 0.5f * screenHeight;

    return true;
}

void MathUtils::CalculateRadarPosition(float& circleX, float& circleY, float& circleSize)
{
    const float baseSize = 265.0f;
    float sizeX, sizeY;
    CalculateRadarPosition(circleX, circleY, sizeX, sizeY, baseSize, baseSize, baseSize, true, 85.0f, 55.0f);
    circleSize = sizeX;
}

void MathUtils::CalculateRadarPosition(float& circleX, float& circleY, float& sizeX, float& sizeY,
                                       float baseSizeCircle, float baseSizeSquareX, float baseSizeSquareY, bool shapeCircle,
                                       float baseOffsetX, float baseOffsetY)
{
    const float baseWidth = 1920.0f;
    const float baseHeight = 1080.0f;

    float screenWidth = (float)RsGlobal.maximumWidth;
    float screenHeight = (float)RsGlobal.maximumHeight;

    float scaleX = screenWidth / baseWidth;
    float scaleY = screenHeight / baseHeight;
    float scale = (scaleX + scaleY) * 0.5f;

    if (shapeCircle)
    {
        sizeX = baseSizeCircle * scale;
        sizeY = sizeX;
    }
    else
    {
        sizeX = baseSizeSquareX * scale;
        sizeY = baseSizeSquareY * scale;
    }

    circleX = baseOffsetX * scaleX;
    circleY = screenHeight - (baseOffsetY * scaleY) - sizeY;
}

float MathUtils::GetRadarProjectionAspect()
{
    return GetRadarProjectionAspect(!RadarConfig::GetRadar3D());
}

float MathUtils::GetRadarProjectionAspect(bool flat2D)
{
    return GetRadarProjectionAspect(flat2D, 1.0f, 1.0f);
}

float MathUtils::GetRadarProjectionAspect(bool flat2D, float rtWidth, float rtHeight)
{
    float rtAspect = (rtWidth > 0.0f && rtHeight > 0.0f) ? (rtHeight / rtWidth) : 1.0f;
    return (flat2D ? 1.0f : (1080.0f / 1920.0f)) * rtAspect;
}

float MathUtils::ScaleRadarLength(float basePx)
{
    const float scaleX = static_cast<float>(RsGlobal.maximumWidth) / 1920.0f;
    const float scaleY = static_cast<float>(RsGlobal.maximumHeight) / 1080.0f;
    const float scaled = basePx * (scaleX + scaleY) * 0.5f;
    return (scaled < 1.0f) ? 1.0f : scaled;
}

float MathUtils::CalculateDistance2D(const D3DXVECTOR3& a, const D3DXVECTOR3& b)
{
    return sqrtf(DistanceSq2D(a, b));
}

float MathUtils::DistanceSq2D(const D3DXVECTOR3& a, const D3DXVECTOR3& b)
{
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

float MathUtils::DistanceSq2D(float ax, float ay, float bx, float by)
{
    float dx = ax - bx;
    float dy = ay - by;
    return dx * dx + dy * dy;
}

bool MathUtils::DirectionToOrbitAngle(const D3DXVECTOR3& fromPos, const D3DXVECTOR3& toPos, float yaw, float& outAngle)
{
    float dx = toPos.x - fromPos.x;
    float dy = toPos.y - fromPos.y;
    float lenSq = dx * dx + dy * dy;
    if (lenSq < 0.0001f)
        return false;
    float len = sqrtf(lenSq);
    float worldAngle = atan2f(dy, dx);
    outAngle = -worldAngle - yaw;
    return true;
}

void MathUtils::BuildFrustumViewProj(const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                     float fov, float nearPlane, float farPlane,
                                     float screenWidth, float screenHeight, float projectionAspect,
                                     D3DXMATRIX& outViewProj)
{
    const bool flat2D = !RadarConfig::GetRadar3D();
    float aspect = (projectionAspect > 0.0f) ? projectionAspect
        : (flat2D ? 1.0f : ((screenWidth > 0.0f && screenHeight > 0.0f) ? (screenHeight / screenWidth) : 1.0f));

    D3DXMATRIX view, proj;
    BuildRadarViewProj(cameraPos, cameraRot, fov, nearPlane, farPlane, flat2D ? 1.0f : aspect, flat2D, view, proj);
    D3DXMatrixMultiply(&outViewProj, &view, &proj);
}

bool MathUtils::IsMapQuadInViewMatrix(float minX, float minY, float maxX, float maxY,
                                      const D3DXMATRIX& viewProj, float ndcMargin)
{
    if (ndcMargin < 0.0f)
        ndcMargin = RadarConfig::GetCullNdcMargin();

    float minNdcX =  FLT_MAX;
    float maxNdcX = -FLT_MAX;
    float minNdcY =  FLT_MAX;
    float maxNdcY = -FLT_MAX;
    int   projected = 0;

    // Ground tiles sit on Z = 0.0f; test the 4 corners directly against precomputed ViewProj.
    const float cxs[4] = { minX, maxX, maxX, minX };
    const float cys[4] = { minY, minY, maxY, maxY };

    auto accumulatePoint = [&](float x, float y)
    {
        const float cw = x * viewProj._14 + y * viewProj._24 + viewProj._44;
        if (cw <= 0.0f)
            return;
        const float cz = x * viewProj._13 + y * viewProj._23 + viewProj._43;
        if (cz < 0.0f || cz > cw)
            return;

        const float invW = 1.0f / cw;
        const float ndcX = (x * viewProj._11 + y * viewProj._21 + viewProj._41) * invW;
        const float ndcY = (x * viewProj._12 + y * viewProj._22 + viewProj._42) * invW;
        if (ndcX < minNdcX) minNdcX = ndcX;
        if (ndcX > maxNdcX) maxNdcX = ndcX;
        if (ndcY < minNdcY) minNdcY = ndcY;
        if (ndcY > maxNdcY) maxNdcY = ndcY;
        ++projected;
    };

    for (int i = 0; i < 4; ++i)
        accumulatePoint(cxs[i], cys[i]);

    // Edge/center midpoints only needed when at least one corner clipped behind near/far/w<=0.
    if (projected < 4)
    {
        const float midX = (minX + maxX) * 0.5f;
        const float midY = (minY + maxY) * 0.5f;
        accumulatePoint(midX, minY);
        accumulatePoint(midX, maxY);
        accumulatePoint(maxX, midY);
        accumulatePoint(minX, midY);
        accumulatePoint(midX, midY);
    }

    if (projected == 0)
        return false;

    const float lo = -1.0f - ndcMargin;
    const float hi =  1.0f + ndcMargin;
    return maxNdcX >= lo && minNdcX <= hi && maxNdcY >= lo && minNdcY <= hi;
}

bool MathUtils::IsMapQuadInView(float minX, float minY, float maxX, float maxY,
                                const D3DXVECTOR3& cameraPos, const D3DXVECTOR3& cameraRot,
                                float fov, float nearPlane, float farPlane,
                                float screenWidth, float screenHeight, float projectionAspect,
                                float ndcMargin)
{
    D3DXMATRIX viewProj;
    BuildFrustumViewProj(cameraPos, cameraRot, fov, nearPlane, farPlane,
                         screenWidth, screenHeight, projectionAspect, viewProj);
    return IsMapQuadInViewMatrix(minX, minY, maxX, maxY, viewProj, ndcMargin);
}
