#include "SettingsMenu.h"
#include "Config.h"
#include "MapOverlay.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "MenuIcons.h"
#include "plugin.h"
#include "RenderWare.h"
#include "CPad.h"
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include <shellapi.h>

bool SettingsMenu::s_opened = false;
bool SettingsMenu::s_keepMapOpened = false;
int SettingsMenu::s_activeCategory = 0; // 0 = Main Page, 1 = Map style, 2 = Live GPS, 3 = Keybind & Info
ID3DXFont* SettingsMenu::s_pFont = nullptr;
ID3DXFont* SettingsMenu::s_pTitleFont = nullptr;
ID3DXFont* SettingsMenu::s_pSmallFont = nullptr;

namespace
{
    struct MenuVertex2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_MENU2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    // SnowyMoon / Claude Design HUD Mods Menu Palette (1:1 with HTML Spec)
    constexpr DWORD COL_BG          = D3DCOLOR_ARGB(245, 14, 15, 22);     // #0e0f16
    constexpr DWORD COL_BTN         = D3DCOLOR_ARGB(255, 5, 5, 9);        // #050509
    constexpr DWORD COL_BTN_H       = D3DCOLOR_ARGB(255, 21, 21, 31);     // #15151f
    constexpr DWORD COL_BTN_ACT     = D3DCOLOR_ARGB(255, 29, 29, 44);     // #1d1d2c
    constexpr DWORD COL_BORDER      = D3DCOLOR_ARGB(255, 35, 35, 47);     // #23232f
    constexpr DWORD COL_TEXT        = D3DCOLOR_ARGB(255, 232, 232, 240);  // #e8e8f0
    constexpr DWORD COL_MUTED       = D3DCOLOR_ARGB(255, 154, 154, 176);  // #9a9ab0
    constexpr DWORD COL_THUMB       = D3DCOLOR_ARGB(255, 59, 59, 94);     // #3b3b5e
    constexpr DWORD COL_THUMB_H     = D3DCOLOR_ARGB(255, 74, 74, 120);    // #4a4a78
    constexpr DWORD COL_ACCENT      = D3DCOLOR_ARGB(255, 139, 92, 246);   // #8b5cf6
    constexpr DWORD COL_DD_SEL      = D3DCOLOR_ARGB(255, 21, 21, 30);     // #15151E Selected / Active card fill
    constexpr DWORD COL_DD_SEL_H    = D3DCOLOR_ARGB(255, 29, 29, 42);     // #1D1D2A Selected / Active card hover
    constexpr DWORD COL_DD_SEL_B    = D3DCOLOR_ARGB(255, 46, 48, 68);     // #2E3044 Clean neutral active border
    constexpr DWORD COL_DD_UNSEL    = D3DCOLOR_ARGB(255, 168, 174, 196);  // #A8AEC4 Unselected item text
    constexpr DWORD COL_PV_BG       = D3DCOLOR_ARGB(255, 16, 18, 26);     // #10121a

    bool g_sampCmdRegistered = false;
    DWORD g_lastActionTick = 0;
    bool g_fontRegistered = false;

    float g_uiScale = 1.0f;
    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;
    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;

    int s_activeSlider = 0;
    bool g_waitMouseRelease = false;
    bool g_listeningForKey = false;
    bool g_colorPickerOpen = false;
    int g_colorPickerTarget = 0; // 0 = Route line color, 1 = Arrow color
    float g_colorPickerX = 0.0f;
    float g_colorPickerY = 0.0f;
    bool g_draggingWheel = false;
    DWORD g_savedToastTick = 0;

    void RgbToHueSat(int r, int g, int b, float& outHue, float& outSat)
    {
        const float rf = r / 255.0f;
        const float gf = g / 255.0f;
        const float bf = b / 255.0f;
        const float maxC = (rf > gf) ? ((rf > bf) ? rf : bf) : ((gf > bf) ? gf : bf);
        const float minC = (rf < gf) ? ((rf < bf) ? rf : bf) : ((gf < bf) ? gf : bf);
        const float delta = maxC - minC;

        outSat = (maxC > 0.001f) ? (delta / maxC) : 0.0f;
        if (delta <= 0.001f)
        {
            outHue = 0.0f;
            return;
        }
        float h = 0.0f;
        if (maxC == rf)
            h = (gf - bf) / delta;
        else if (maxC == gf)
            h = 2.0f + (bf - rf) / delta;
        else
            h = 4.0f + (rf - gf) / delta;

        h /= 6.0f;
        if (h < 0.0f) h += 1.0f;
        outHue = h;
    }

    void HsvToRgb(float h, float s, float v, int& outR, int& outG, int& outB)
    {
        if (s <= 0.001f)
        {
            int val = static_cast<int>(v * 255.0f + 0.5f);
            outR = val; outG = val; outB = val;
            return;
        }
        float h6 = h * 6.0f;
        int i = static_cast<int>(h6);
        float f = h6 - static_cast<float>(i);
        float p = v * (1.0f - s);
        float q = v * (1.0f - s * f);
        float t = v * (1.0f - s * (1.0f - f));
        float r = 0.0f, g = 0.0f, b = 0.0f;
        switch (i % 6)
        {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        case 5: r = v; g = p; b = q; break;
        }
        outR = static_cast<int>(r * 255.0f + 0.5f);
        outG = static_cast<int>(g * 255.0f + 0.5f);
        outB = static_cast<int>(b * 255.0f + 0.5f);
    }

    void DrawColorWheelFan(IDirect3DDevice9* pDevice, float cx, float cy, float radius, int numSegments = 48)
    {
        std::vector<MenuVertex2D> verts(numSegments + 2);
        verts[0] = { cx, cy, 0.0f, 1.0f, D3DCOLOR_ARGB(255, 255, 255, 255) };
        const float step = (2.0f * 3.14159265f) / static_cast<float>(numSegments);
        for (int i = 0; i <= numSegments; ++i)
        {
            float ang = static_cast<float>(i) * step;
            float hue = static_cast<float>(i % numSegments) / static_cast<float>(numSegments);
            int r, g, b;
            HsvToRgb(hue, 1.0f, 1.0f, r, g, b);
            verts[i + 1] = { cx + cosf(ang) * radius, cy + sinf(ang) * radius, 0.0f, 1.0f, D3DCOLOR_ARGB(255, r, g, b) };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, numSegments, verts.data(), sizeof(MenuVertex2D));
    }

    void TriggerSavedToast()
    {
        g_savedToastTick = GetTickCount();
    }

    struct ActiveDropdownInfo
    {
        int id = 0; // 100 = Mod Selector, 1 = Map style, 2 = Map scale, 3 = Line color, 4 = Line thickness, 5 = Pointer type, 6 = Arrow color
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        int selectedIdx = 0;
        std::vector<std::string> items;
        std::vector<int> itemMeta;
        std::vector<DWORD> itemColors;
    };
    ActiveDropdownInfo g_activeDropdown;

    // Map preview textures (7 styles) + player radar icon preview
    IDirect3DTexture9* g_previewTex[8] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
    int g_previewLoaded = -1;
    IDirect3DTexture9* g_previewPlayerTex = nullptr;

    void DrawRoundedBox(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD fillCol, DWORD borderCol)
    {
        if (w <= 0.0f || h <= 0.0f) return;
        const int maxR = static_cast<int>((std::min)(w, h) * 0.5f);
        int ir = static_cast<int>(r);
        if (ir > maxR) ir = maxR;
        if (ir <= 0)
        {
            MenuIcons::DrawFilledBox(pDevice, x, y, w, h, fillCol);
            if ((borderCol >> 24) != 0)
                MenuIcons::DrawRectOutline(pDevice, x, y, w, h, 1.0f, borderCol);
            return;
        }

        for (int row = 0; row < ir; ++row)
        {
            float dy = static_cast<float>(ir - row) - 0.5f;
            float dx = static_cast<float>(ir) - std::sqrt(static_cast<float>(ir * ir) - dy * dy);
            int inset = static_cast<int>(std::floor(dx + 0.5f));
            float rx = x + static_cast<float>(inset);
            float rw = w - static_cast<float>(inset * 2);
            MenuIcons::DrawFilledBox(pDevice, rx, y + static_cast<float>(row), rw, 1.0f, fillCol);
            MenuIcons::DrawFilledBox(pDevice, rx, y + h - 1.0f - static_cast<float>(row), rw, 1.0f, fillCol);
        }
        MenuIcons::DrawFilledBox(pDevice, x, y + static_cast<float>(ir), w, h - static_cast<float>(ir * 2), fillCol);

        if ((borderCol >> 24) != 0)
        {
            MenuIcons::DrawFilledBox(pDevice, x + static_cast<float>(ir), y, w - static_cast<float>(ir * 2), 1.0f, borderCol);
            MenuIcons::DrawFilledBox(pDevice, x + static_cast<float>(ir), y + h - 1.0f, w - static_cast<float>(ir * 2), 1.0f, borderCol);
            MenuIcons::DrawFilledBox(pDevice, x, y + static_cast<float>(ir), 1.0f, h - static_cast<float>(ir * 2), borderCol);
            MenuIcons::DrawFilledBox(pDevice, x + w - 1.0f, y + static_cast<float>(ir), 1.0f, h - static_cast<float>(ir * 2), borderCol);

            int prevInset = ir;
            for (int row = 0; row < ir; ++row)
            {
                float dy = static_cast<float>(ir - row) - 0.5f;
                float dx = static_cast<float>(ir) - std::sqrt(static_cast<float>(ir * ir) - dy * dy);
                int inset = static_cast<int>(std::floor(dx + 0.5f));
                int span = (prevInset > inset) ? (prevInset - inset) : 1;
                MenuIcons::DrawFilledBox(pDevice, x + static_cast<float>(inset), y + static_cast<float>(row), static_cast<float>(span), 1.0f, borderCol);
                MenuIcons::DrawFilledBox(pDevice, x + w - static_cast<float>(inset + span), y + static_cast<float>(row), static_cast<float>(span), 1.0f, borderCol);
                MenuIcons::DrawFilledBox(pDevice, x + static_cast<float>(inset), y + h - 1.0f - static_cast<float>(row), static_cast<float>(span), 1.0f, borderCol);
                MenuIcons::DrawFilledBox(pDevice, x + w - static_cast<float>(inset + span), y + h - 1.0f - static_cast<float>(row), static_cast<float>(span), 1.0f, borderCol);
                prevInset = inset;
            }
        }
    }

    void DrawCloseX(IDirect3DDevice9* pDevice, float cx, float cy, float sz, DWORD color)
    {
        const float halfSz = sz * 0.5f;
        MenuIcons::DrawThickLine(pDevice, cx - halfSz, cy - halfSz, cx + halfSz, cy + halfSz, 1.8f * g_uiScale, color);
        MenuIcons::DrawThickLine(pDevice, cx + halfSz, cy - halfSz, cx - halfSz, cy + halfSz, 1.8f * g_uiScale, color);
    }

    void DrawDropdownTriangle(IDirect3DDevice9* pDevice, float cx, float cy, bool open, DWORD color)
    {
        MenuVertex2D verts[3];
        const float halfW = 5.0f * g_uiScale;
        const float halfH = 3.5f * g_uiScale;
        if (!open)
        {
            verts[0] = { cx - halfW, cy - halfH, 0.0f, 1.0f, color };
            verts[1] = { cx + halfW, cy - halfH, 0.0f, 1.0f, color };
            verts[2] = { cx,         cy + halfH + 0.5f * g_uiScale, 0.0f, 1.0f, color };
        }
        else
        {
            verts[0] = { cx - halfW, cy + halfH, 0.0f, 1.0f, color };
            verts[1] = { cx,         cy - halfH - 0.5f * g_uiScale, 0.0f, 1.0f, color };
            verts[2] = { cx + halfW, cy + halfH, 0.0f, 1.0f, color };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, verts, sizeof(MenuVertex2D));
    }

    void DrawModIconByTab(IDirect3DDevice9* pDevice, ModuriNav::ModuriTab tab, float cx, float cy, DWORD col)
    {
        switch (tab)
        {
        case ModuriNav::ModuriTab::Hud:       MenuIcons::DrawIconHUD(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Minimap:   MenuIcons::DrawIconRadar(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Speedo:    MenuIcons::DrawIconGauge(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Map:       MenuIcons::DrawIconMap(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Overwatch: MenuIcons::DrawIconCrosshair(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Dialogs:   MenuIcons::DrawIconDialogs(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Grass:     MenuIcons::DrawIconGrass(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Fixes:      MenuIcons::DrawIconFixes(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Neon:       MenuIcons::DrawIconNeon(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::Borderless: MenuIcons::DrawIconBorderless(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::ModManager: MenuIcons::DrawIconModManager(pDevice, cx, cy, col); break;
        case ModuriNav::ModuriTab::LowFps:     MenuIcons::DrawIconGauge(pDevice, cx, cy, col); break;
        default: break;
        }
    }

    void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color)
    {
        const int numSegments = 24;
        std::vector<MenuVertex2D> verts(numSegments + 1);
        for (int i = 0; i <= numSegments; ++i)
        {
            const float angle = (2.0f * 3.14159265f * i) / numSegments;
            verts[i].x = cx + cosf(angle) * r;
            verts[i].y = cy + sinf(angle) * r;
            verts[i].z = 0.0f;
            verts[i].rhw = 1.0f;
            verts[i].color = color;
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_LINESTRIP, numSegments, verts.data(), sizeof(MenuVertex2D));
    }

    void DrawCircleSolid(IDirect3DDevice9* pDevice, float cx, float cy, float r, DWORD color)
    {
        const int numSegments = 20;
        std::vector<MenuVertex2D> verts(numSegments + 2);
        verts[0] = { cx, cy, 0.0f, 1.0f, color };
        for (int i = 0; i <= numSegments; ++i)
        {
            const float angle = (2.0f * 3.14159265f * i) / numSegments;
            verts[i + 1] = { cx + cosf(angle) * r, cy + sinf(angle) * r, 0.0f, 1.0f, color };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, numSegments, verts.data(), sizeof(MenuVertex2D));
    }

    void DrawThickLine2D(IDirect3DDevice9* pDevice, float x1, float y1, float x2, float y2, float width, DWORD color)
    {
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        float nx = (-dy / len) * (width * 0.5f);
        float ny = (dx / len) * (width * 0.5f);

        MenuVertex2D verts[4] = {
            { x1 + nx, y1 + ny, 0.0f, 1.0f, color },
            { x2 + nx, y2 + ny, 0.0f, 1.0f, color },
            { x1 - nx, y1 - ny, 0.0f, 1.0f, color },
            { x2 - nx, y2 - ny, 0.0f, 1.0f, color },
        };
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(MenuVertex2D));
    }

    void DrawPreviewDartArrow(IDirect3DDevice9* pDevice, float cx, float cy, float cursorSize, float angleRad, DWORD arrowColor)
    {
        const float cosA = cosf(angleRad);
        const float sinA = sinf(angleRad);
        auto rotPt = [&](float px, float py, float& ox, float& oy) {
            ox = cx + px * cosA - py * sinA;
            oy = cy + px * sinA + py * cosA;
        };

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);

        const DWORD outlineCol = D3DCOLOR_ARGB(255, 0, 0, 0);
        float tipX, tipY, leftX, leftY, rightX, rightY, backX, backY;
        rotPt(0.0f, -cursorSize * 1.15f, tipX, tipY);
        rotPt(-cursorSize * 0.72f, cursorSize * 0.74f, leftX, leftY);
        rotPt(cursorSize * 0.72f, cursorSize * 0.74f, rightX, rightY);
        rotPt(0.0f, cursorSize * 0.34f, backX, backY);

        MenuVertex2D outTris[6] = {
            { tipX, tipY, 0.0f, 1.0f, outlineCol },
            { leftX, leftY, 0.0f, 1.0f, outlineCol },
            { backX, backY, 0.0f, 1.0f, outlineCol },
            { tipX, tipY, 0.0f, 1.0f, outlineCol },
            { backX, backY, 0.0f, 1.0f, outlineCol },
            { rightX, rightY, 0.0f, 1.0f, outlineCol }
        };
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, outTris, sizeof(MenuVertex2D));

        float tipX2, tipY2, leftX2, leftY2, rightX2, rightY2, backX2, backY2;
        rotPt(0.0f, -cursorSize * 0.90f, tipX2, tipY2);
        rotPt(-cursorSize * 0.54f, cursorSize * 0.54f, leftX2, leftY2);
        rotPt(cursorSize * 0.54f, cursorSize * 0.54f, rightX2, rightY2);
        rotPt(0.0f, cursorSize * 0.18f, backX2, backY2);

        const DWORD solidCol = (arrowColor & 0x00FFFFFF) | 0xFF000000;
        MenuVertex2D inTris[6] = {
            { tipX2, tipY2, 0.0f, 1.0f, solidCol },
            { leftX2, leftY2, 0.0f, 1.0f, solidCol },
            { backX2, backY2, 0.0f, 1.0f, solidCol },
            { tipX2, tipY2, 0.0f, 1.0f, solidCol },
            { backX2, backY2, 0.0f, 1.0f, solidCol },
            { rightX2, rightY2, 0.0f, 1.0f, solidCol }
        };
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, inTris, sizeof(MenuVertex2D));
    }

    HWND GetMainWindow()
    {
        if (RsGlobal.ps && RsGlobal.ps->window)
            return RsGlobal.ps->window;
        return GetActiveWindow();
    }

    void RegisterInterFont()
    {
        if (g_fontRegistered) return;
        g_fontRegistered = ModuriFont::EnsureInterLoaded();
    }

    void LoadPreviewTexture(IDirect3DDevice9* pDev, int style)
    {
        if (style < 0 || style > 7) return;
        if (g_previewTex[style])
        {
            g_previewLoaded = style;
            return;
        }

        const char* names[] = {
            "map.png", "mapsa.png", "map3d.png", "mapaculocatii.png",
            "transparentmap.png", "darktransparentmap.png", "redesignedmap.png", "mapwinter.png"
        };
        char path[MAX_PATH];
        GetModuleFileNameA(NULL, path, MAX_PATH);
        char* sl = strrchr(path, '\\');
        if (sl) *(sl + 1) = '\0';
        strcat_s(path, "MapaPeM\\");

        if (!g_previewPlayerTex)
        {
            char plaFull[MAX_PATH];
            sprintf_s(plaFull, "%spla.png", path);
            D3DXCreateTextureFromFileA(pDev, plaFull, &g_previewPlayerTex);
        }

        char thumbFull[MAX_PATH];
        sprintf_s(thumbFull, "%sthumb_%s", path, names[style]);
        if (GetFileAttributesA(thumbFull) != INVALID_FILE_ATTRIBUTES)
        {
            D3DXCreateTextureFromFileExA(pDev, thumbFull, 180, 180, 1, 0,
                D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DX_FILTER_LINEAR,
                D3DX_FILTER_LINEAR, 0, NULL, NULL, &g_previewTex[style]);
        }
        else
        {
            char full[MAX_PATH];
            sprintf_s(full, "%s%s", path, names[style]);
            D3DXCreateTextureFromFileExA(pDev, full, 180, 180, 1, 0,
                D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DX_FILTER_LINEAR,
                D3DX_FILTER_LINEAR, 0, NULL, NULL, &g_previewTex[style]);
        }
        g_previewLoaded = style;
    }

    std::string GetKeyDisplayName(int vk)
    {
        if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
        if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
        switch (vk)
        {
        case VK_CAPITAL: return "CAPS";
        case VK_MENU: return "ALT";
        case VK_CONTROL: return "CTRL";
        case VK_SHIFT: return "SHIFT";
        case VK_TAB: return "TAB";
        case VK_SPACE: return "SPACE";
        case VK_OEM_3: return "~";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_1: return ";";
        case VK_OEM_2: return "/";
        case VK_OEM_4: return "[";
        case VK_OEM_6: return "]";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_PLUS: return "+";
        default:
            char buf[16];
            sprintf_s(buf, "VK_%d", vk);
            return buf;
        }
    }

    void ApplyDropdownChoice(int dropdownId, int selectedIdx)
    {
        switch (dropdownId)
        {
        case 1: // Map style
            Config::s_mapStyle = std::clamp(selectedIdx, 0, 7);
            MapOverlay::ReloadMapTexture();
            Config::Save();
            TriggerSavedToast();
            break;
        case 2: // Map scale
            {
                const auto& sizes = Config::GetMapSizePresets();
                if (selectedIdx >= 0 && selectedIdx < static_cast<int>(sizes.size()))
                {
                    Config::s_mapSizePercent = sizes[selectedIdx];
                    Config::Save();
                    TriggerSavedToast();
                }
            }
            break;
        case 3: // Route line color
            {
                const auto& presets = Config::GetColorPresets();
                if (selectedIdx >= 0 && selectedIdx < static_cast<int>(presets.size()))
                {
                    Config::s_lineColorIndex = selectedIdx;
                    Config::s_gpsLineColor = presets[selectedIdx].color;
                    Config::Save();
                    TriggerSavedToast();
                }
            }
            break;
        case 4: // Line thickness
            {
                const auto& widths = Config::GetLineWidthPresets();
                if (selectedIdx >= 0 && selectedIdx < static_cast<int>(widths.size()))
                {
                    Config::s_gpsLineWidth = widths[selectedIdx];
                    Config::Save();
                    TriggerSavedToast();
                }
            }
            break;
        case 5: // Pointer type
            Config::s_playerIconType = std::clamp(selectedIdx, 0, 1);
            Config::Save();
            TriggerSavedToast();
            break;
        case 6: // Arrow color
            {
                const auto& presets = Config::GetColorPresets();
                if (selectedIdx >= 0 && selectedIdx < static_cast<int>(presets.size()))
                {
                    Config::s_arrowColorIndex = selectedIdx;
                    Config::s_arrowColor = presets[selectedIdx].color;
                    Config::Save();
                    TriggerSavedToast();
                }
            }
            break;
        default:
            break;
        }
    }
}

void SettingsMenu::Initialize()
{
    s_opened = false;
    s_keepMapOpened = false;
    s_activeCategory = 0;
    g_listeningForKey = false;
    g_activeDropdown.id = 0;
    s_activeSlider = 0;
    g_waitMouseRelease = false;
}

static IDirect3DStateBlock9* s_pMenuSB = nullptr;
static IDirect3DDevice9*     s_menuSbDev = nullptr;

void SettingsMenu::Shutdown()
{
    if (s_pMenuSB) { s_pMenuSB->Release(); s_pMenuSB = nullptr; }
    s_menuSbDev = nullptr;
    if (s_opened)
    {
        SampUtils::ToggleCursor(false);
    }
    if (s_pFont) { s_pFont->Release(); s_pFont = nullptr; }
    if (s_pTitleFont) { s_pTitleFont->Release(); s_pTitleFont = nullptr; }
    if (s_pSmallFont) { s_pSmallFont->Release(); s_pSmallFont = nullptr; }
    for (int i = 0; i < 8; i++)
    {
        if (g_previewTex[i]) { g_previewTex[i]->Release(); g_previewTex[i] = nullptr; }
    }
    if (g_previewPlayerTex) { g_previewPlayerTex->Release(); g_previewPlayerTex = nullptr; }
    g_previewLoaded = -1;
    g_listeningForKey = false;
    g_activeDropdown.id = 0;
    s_activeSlider = 0;
    g_waitMouseRelease = false;
    s_keepMapOpened = false;
    s_opened = false;
}

bool SettingsMenu::IsOpen()
{
    return s_opened;
}

bool SettingsMenu::IsKeepMapOpened()
{
    return s_keepMapOpened;
}

void SettingsMenu::Toggle()
{
    if (s_opened)
        Close();
    else
        Open();
}

static DWORD g_openTick = 0;

void SettingsMenu::Open(float x, float y)
{
    if (x >= 0.0f && y >= 0.0f)
    {
        g_winPosX = x;
        g_winPosY = y;
    }
    else
    {
        g_winPosX = -1.0f;
        g_winPosY = -1.0f;
    }
    s_opened = true;
    s_activeCategory = 0;
    g_activeDropdown.id = 0;
    s_activeSlider = 0;
    g_waitMouseRelease = false;
    g_colorPickerOpen = false;
    g_openTick = GetTickCount();
    SampUtils::ToggleCursor(true);
    while (ShowCursor(TRUE) < 0);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
}

void SettingsMenu::Close()
{
    if (s_opened)
    {
        s_opened = false;
        s_keepMapOpened = false;
        s_activeCategory = 0;
        g_listeningForKey = false;
        g_colorPickerOpen = false;
        g_draggingWheel = false;
        g_activeDropdown.id = 0;
        s_activeSlider = 0;
        g_waitMouseRelease = false;
        SampUtils::ToggleCursor(false);
        while (ShowCursor(FALSE) >= 0);
        CPad* pad = CPad::GetPad(0);
        if (pad)
        {
            pad->DisablePlayerControls = 0;
            CPad::ClearMouseHistory();
        }
    }
}

void SettingsMenu::GetPosition(float& x, float& y)
{
    x = g_winPosX;
    y = g_winPosY;
}

void SettingsMenu::SetPosition(float x, float y)
{
    g_winPosX = x;
    g_winPosY = y;
}

extern "C" __declspec(dllexport) void Moduri_OpenMapSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseMapSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsMapSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice) return;
    RegisterInterFont();
    const char* fontFace = g_fontRegistered ? "Inter" : "Segoe UI";

    const int targetMainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
    const int targetTitleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
    const int targetSmallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);

    static int s_curFontH = 0;
    if (s_pFont && s_curFontH != targetMainH)
    {
        if (s_pFont) { s_pFont->Release(); s_pFont = nullptr; }
        if (s_pTitleFont) { s_pTitleFont->Release(); s_pTitleFont = nullptr; }
        if (s_pSmallFont) { s_pSmallFont->Release(); s_pSmallFont = nullptr; }
    }
    s_curFontH = targetMainH;

    if (!s_pFont)
    {
        D3DXCreateFontA(pDevice, targetMainH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, fontFace, &s_pFont);
        if (!s_pFont)
            D3DXCreateFontA(pDevice, targetMainH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pFont);
    }
    if (!s_pTitleFont)
    {
        D3DXCreateFontA(pDevice, targetTitleH, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, fontFace, &s_pTitleFont);
        if (!s_pTitleFont)
            D3DXCreateFontA(pDevice, targetTitleH, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pTitleFont);
    }
    if (!s_pSmallFont)
    {
        D3DXCreateFontA(pDevice, targetSmallH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, fontFace, &s_pSmallFont);
        if (!s_pSmallFont)
            D3DXCreateFontA(pDevice, targetSmallH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &s_pSmallFont);
    }
}

void SettingsMenu::DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
{
    MenuIcons::DrawFilledBox(pDevice, x, y, w, h, color);
}

void SettingsMenu::DrawBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
{
    MenuIcons::DrawRectOutline(pDevice, x, y, w, h, thickness, color);
}

void SettingsMenu::DrawTextString(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format)
{
    if (!pFont || !text) return;
    RECT rc;
    rc.left = static_cast<LONG>(x);
    rc.top = static_cast<LONG>(y);
    rc.right = static_cast<LONG>(x + w);
    rc.bottom = static_cast<LONG>(y + h + 8.0f);
    pFont->DrawTextA(nullptr, text, -1, &rc, format | DT_NOCLIP, color);
}

bool SettingsMenu::DrawSwitch(IDirect3DDevice9*, float, float, bool, float, float, bool) { return false; }
bool SettingsMenu::DrawDropdownCompact(IDirect3DDevice9*, const char*, float, float, float, float, bool, float, float, bool) { return false; }
bool SettingsMenu::DrawSliderCompact(IDirect3DDevice9*, float, float, float, float, float&, const char*, float, float, bool, int) { return false; }
bool SettingsMenu::DrawColorSwatchCompact(IDirect3DDevice9*, float, float, float, float, DWORD, const char*, bool, float, float, bool) { return false; }

void SettingsMenu::DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy)
{
    const float s = std::clamp(g_uiScale, 0.85f, 2.2f);
    auto DrawArrowPoly = [&](float ox, float oy, DWORD color) {
        MenuVertex2D verts[12] = {
            { ox + 0.0f * s,  oy + 0.0f * s,  0.0f, 1.0f, color },
            { ox + 0.0f * s,  oy + 18.0f * s, 0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 14.0f * s, 0.0f, 1.0f, color },
            { ox + 0.0f * s,  oy + 0.0f * s,  0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 14.0f * s, 0.0f, 1.0f, color },
            { ox + 13.5f * s, oy + 12.5f * s, 0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 14.0f * s, 0.0f, 1.0f, color },
            { ox + 8.0f * s,  oy + 22.0f * s, 0.0f, 1.0f, color },
            { ox + 11.5f * s, oy + 20.5f * s, 0.0f, 1.0f, color },
            { ox + 4.5f * s,  oy + 14.0f * s, 0.0f, 1.0f, color },
            { ox + 11.5f * s, oy + 20.5f * s, 0.0f, 1.0f, color },
            { ox + 8.0f * s,  oy + 12.5f * s, 0.0f, 1.0f, color }
        };
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, verts, sizeof(MenuVertex2D));
    };

    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    pDevice->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    pDevice->SetFVF(FVF_MENU2D);

    DrawArrowPoly(cx + 2.0f * s, cy + 2.0f * s, D3DCOLOR_ARGB(130, 0, 0, 0));
    DrawArrowPoly(cx - 1.0f * s, cy,            D3DCOLOR_ARGB(255, 12, 12, 15));
    DrawArrowPoly(cx + 1.0f * s, cy,            D3DCOLOR_ARGB(255, 12, 12, 15));
    DrawArrowPoly(cx,            cy - 1.0f * s, D3DCOLOR_ARGB(255, 12, 12, 15));
    DrawArrowPoly(cx,            cy + 1.0f * s, D3DCOLOR_ARGB(255, 12, 12, 15));
    DrawArrowPoly(cx + 1.0f * s, cy + 1.0f * s, D3DCOLOR_ARGB(255, 12, 12, 15));
    DrawArrowPoly(cx, cy, D3DCOLOR_ARGB(255, 255, 255, 255));
}

void SettingsMenu::TryRegisterSampCommand()
{
    if (g_sampCmdRegistered) return;
    auto openMapCmd = [](const char*) { SettingsMenu::Toggle(); };
    if (SampUtils::RegisterChatCommand("gpsmap", openMapCmd))
    {
        SampUtils::RegisterChatCommand("modmap", openMapCmd);
        SampUtils::RegisterChatCommand("mapmod", openMapCmd);
        auto moduriCmd = [](const char*) {
            if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen())
            {
                SettingsMenu::Close();
                ModuriNav::CloseAnyOpenMenu();
            }
            else
            {
                if (HMODULE hMM = GetModuleHandleA("ModManager.asi"))
                {
                    using OpenFn = void(*)(float, float);
                    if (auto openMM = reinterpret_cast<OpenFn>(GetProcAddress(hMM, "Moduri_OpenModManagerSettings")))
                    {
                        openMM(-1.0f, -1.0f);
                        return;
                    }
                }
                SettingsMenu::Open();
            }
        };
        SampUtils::RegisterChatCommand("moduri", moduriCmd);
        SampUtils::RegisterChatCommand("mods", moduriCmd);
        SampUtils::RegisterChatCommand("hudmods", moduriCmd);
        g_sampCmdRegistered = true;
    }
}

void SettingsMenu::Process()
{
    TryRegisterSampCommand();
    ModuriWelcome::Update(Config::GetIniPath().c_str());

    const DWORD now = GetTickCount();
    if (!s_opened) return;

    if (g_listeningForKey)
    {
        if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
        {
            g_lastActionTick = now;
            g_listeningForKey = false;
            return;
        }

        for (int vk = 0x08; vk <= 0xFE; ++vk)
        {
            if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2)
                continue;

            if ((GetAsyncKeyState(vk) & 0x8000) && (now - g_lastActionTick > 250))
            {
                g_lastActionTick = now;
                Config::s_mapKey = vk;
                Config::Save();
                TriggerSavedToast();
                g_listeningForKey = false;
                break;
            }
        }
    }
    else
    {
        if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
        {
            g_lastActionTick = now;
            if (g_colorPickerOpen)
            {
                g_colorPickerOpen = false;
                g_draggingWheel = false;
                return;
            }
            if (g_activeDropdown.id != 0)
            {
                g_activeDropdown.id = 0;
                return;
            }
            Toggle();
            return;
        }
    }

    SampUtils::ToggleCursor(true);
    CPad* pad = CPad::GetPad(0);
    if (pad) pad->DisablePlayerControls = 1;
    CPad::NewMouseControllerState.x = 0.0f;
    CPad::NewMouseControllerState.y = 0.0f;
    CPad::NewMouseControllerState.z = 0.0f;
    CPad::NewMouseControllerState.lmb = 0;
    CPad::NewMouseControllerState.rmb = 0;
    CPad::ClearMouseHistory();
}

void SettingsMenu::Render()
{
    Process();
    if (!s_opened) return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!pDevice) return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);

    const float baseScreenH = 1080.0f;
    g_uiScale = std::clamp(screenH / baseScreenH, 0.65f, 3.5f);

    EnsureFonts(pDevice, g_uiScale);

    if (s_pMenuSB && s_menuSbDev != pDevice)
    {
        s_pMenuSB->Release();
        s_pMenuSB = nullptr;
        s_menuSbDev = nullptr;
    }
    if (!s_pMenuSB)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &s_pMenuSB)) || !s_pMenuSB)
            return;
        s_menuSbDev = pDevice;
    }
    s_pMenuSB->Capture();

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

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
    pDevice->SetRenderState(D3DRS_COLORWRITEENABLE,
        D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
        D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);

    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    HWND hWnd = GetMainWindow();
    ScreenToClient(hWnd, &pt);

    RECT clientRect{};
    GetClientRect(hWnd, &clientRect);
    const float clientW = static_cast<float>(clientRect.right - clientRect.left);
    const float clientH = static_cast<float>(clientRect.bottom - clientRect.top);
    const float scaleX = (clientW > 0.0f) ? (screenW / clientW) : 1.0f;
    const float scaleY = (clientH > 0.0f) ? (screenH / clientH) : 1.0f;
    const float mouseX = static_cast<float>(pt.x) * scaleX;
    const float mouseY = static_cast<float>(pt.y) * scaleY;

    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (!lmbDown)
        g_waitMouseRelease = false;
    static bool s_lmbWasDown = true;
    const bool justOpened = (GetTickCount() - g_openTick < 200);
    const bool lmbClicked = lmbDown && !s_lmbWasDown && !justOpened;
    const bool lmbReleased = !lmbDown && s_lmbWasDown;
    s_lmbWasDown = lmbDown;

    const int initialDropdownId = g_activeDropdown.id;
    const bool wasPickerOpen = g_colorPickerOpen;
    const int prevPickerTarget = g_colorPickerTarget;
    const bool popupOpen = (g_activeDropdown.id != 0) || g_colorPickerOpen;
    const bool uiBlocked = popupOpen || g_waitMouseRelease;

    struct ModRailEntry { ModuriNav::ModuriTab tab; const char* name; };
    const ModRailEntry allModEntries[12] = {
        { ModuriNav::ModuriTab::Hud,       "Card HUD" },
        { ModuriNav::ModuriTab::Minimap,   "Minimap (3D)" },
        { ModuriNav::ModuriTab::Speedo,    "Speedometer" },
        { ModuriNav::ModuriTab::Map,       "Map (M)" },
        { ModuriNav::ModuriTab::Overwatch, "Overwatch" },
        { ModuriNav::ModuriTab::Dialogs,   "Dialogs" },
        { ModuriNav::ModuriTab::Grass,     "3D Grass" },
        { ModuriNav::ModuriTab::Fixes,      "Police Lights" },
        { ModuriNav::ModuriTab::Neon,       "Neon Lights" },
        { ModuriNav::ModuriTab::Borderless, "Borderless" },
        { ModuriNav::ModuriTab::ModManager, "Mod Commands" },
        { ModuriNav::ModuriTab::LowFps,     "LOW FPS?" }
    };
    std::vector<ModRailEntry> availMods;
    for (const auto& m : allModEntries)
    {
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Map))
            availMods.push_back(m);
    }

    static int s_resizingEdge = 0;
    static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
    bool railCollapsed = ModuriNav::IsRailCollapsed();
    float colFactor = ModuriNav::GetColWidthFactor();
    const float padX = 14.0f * g_uiScale;
    const float splitGap = 14.0f * g_uiScale;
    const float colGap = 12.0f * g_uiScale;
    const float baseColW = 314.0f;
    float railW = (railCollapsed ? 44.0f : 192.0f) * g_uiScale;
    float colW = baseColW * colFactor * g_uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 42.0f * g_uiScale;
    const float gapY = 9.0f * g_uiScale;
    const float titleBarH = 48.0f * g_uiScale;
    const float pvH = 118.0f * g_uiScale;
    const float pvBlockH = 22.0f * g_uiScale + pvH;

    const float col1ContentH = 4.0f * (btnH + gapY) + pvBlockH + gapY;
    const float col2ContentH = 7.0f * (btnH + gapY);
    const float railContentH = static_cast<float>(ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Map, 6)) * (btnH + gapY);
    const float bodyH = (std::max)(col1ContentH, (std::max)(col2ContentH, railContentH));
    const float winH = titleBarH + 30.0f * g_uiScale + bodyH + (btnH + gapY) + 28.0f * g_uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, uiBlocked,
        padX, splitGap, colGap, baseColW, titleBarH, g_uiScale,
        g_winPosX, g_winPosY, winW, winH,
        railCollapsed, colFactor,
        s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
        resizeHover);
    if (s_resizingEdge != 0)
    {
        railW = (railCollapsed ? 44.0f : 192.0f) * g_uiScale;
        colW = baseColW * colFactor * g_uiScale;
        rightAreaOffX = padX + railW + splitGap * 2.0f;
        rightAreaW = colW * 2.0f + colGap;
        winW = rightAreaOffX + rightAreaW + padX;
        g_activeDropdown.id = 0;
        g_colorPickerOpen = false;
    }

    const float closeAreaW = 42.0f * g_uiScale;
    const bool inTitleBar = (mouseX >= g_winPosX && mouseX <= g_winPosX + winW - closeAreaW &&
                             mouseY >= g_winPosY && mouseY <= g_winPosY + titleBarH);
    if (lmbClicked && inTitleBar && !uiBlocked && s_resizingEdge == 0)
    {
        g_dragging = true;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased) g_dragging = false;

    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = std::clamp(g_winPosX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
    g_winPosY = std::clamp(g_winPosY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const bool uiClicked = lmbClicked && !uiBlocked && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown    = lmbDown && !uiBlocked && !g_dragging && (s_resizingEdge == 0);

    // Outer Shadow & Window Shell (6px rounded)
    DrawRoundedBox(pDevice, winX + 4.0f * g_uiScale, winY + 6.0f * g_uiScale, winW, winH, 6.0f * g_uiScale, D3DCOLOR_ARGB(140, 0, 0, 0), 0);
    DrawRoundedBox(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, COL_BG, COL_BORDER);

    auto finishAndExit = [&]() {
        s_pMenuSB->Apply();
        pDevice->SetTransform(D3DTS_WORLD, &matWorld);
        pDevice->SetTransform(D3DTS_VIEW, &matView);
        pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
        pDevice->SetViewport(&vp);
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    };

    // Title bar
    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * g_uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleBarH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - Map (M)", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    const float closeX = winX + winW - closeAreaW;
    const bool closeHov = !uiBlocked && (mouseX >= closeX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleBarH);
    const float cxCross = closeX + closeAreaW * 0.5f;
    const float cyCross = winY + titleBarH * 0.5f;
    DrawCloseX(pDevice, cxCross, cyCross, 12.0f * g_uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
    if (closeHov && uiClicked)
    {
        Close();
        finishAndExit();
        return;
    }

    // ========================================================
    // WIDGET HELPERS
    // ========================================================
    auto DrawSnowyButton = [&](const char* labelText, float x, float y, float w, float h = 0.0f, bool waitHighlight = false) -> bool {
        if (h <= 0.0f) h = btnH;
        const bool hov = !uiBlocked && (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const bool act = hov && uiDown;
        const DWORD bgCol = act ? COL_BTN_ACT : (hov ? COL_BTN_H : COL_BTN);
        const DWORD borCol = waitHighlight ? COL_ACCENT : (hov ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER);
        DrawRoundedBox(pDevice, x, y, w, h, 3.0f * g_uiScale, bgCol, borCol);
        if (s_pFont && labelText && labelText[0] == '<' && labelText[1] == '-' && labelText[2] == ' ')
        {
            const char* cleanText = labelText + 3;
            RECT rcCalc = { 0, 0, 0, 0 };
            s_pFont->DrawTextA(nullptr, cleanText, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            const float arrowW = 14.0f * g_uiScale;
            const float arrowGap = 9.0f * g_uiScale;
            const float startX = x + (w - (arrowW + arrowGap + textW)) * 0.5f;
            const float arrowCy = y + h * 0.5f;

            MenuIcons::DrawThickLine(pDevice, startX + 0.5f, arrowCy, startX + arrowW, arrowCy, 1.6f * g_uiScale, COL_TEXT);
            MenuIcons::DrawThickLine(pDevice, startX, arrowCy + 0.3f, startX + 5.5f * g_uiScale, arrowCy - 5.0f * g_uiScale, 1.6f * g_uiScale, COL_TEXT);
            MenuIcons::DrawThickLine(pDevice, startX, arrowCy - 0.3f, startX + 5.5f * g_uiScale, arrowCy + 5.0f * g_uiScale, 1.6f * g_uiScale, COL_TEXT);

            RECT rcText = { static_cast<LONG>(startX + arrowW + arrowGap), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            s_pFont->DrawTextA(nullptr, cleanText, -1, &rcText, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }
        else if (s_pFont)
        {
            RECT rcText = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            s_pFont->DrawTextA(nullptr, labelText, -1, &rcText, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }
        return (hov && uiClicked);
    };

    auto DrawSnowyToggle = [&](const char* nameText, bool state, float x, float w, float& yPos) -> bool {
        char buf[128];
        sprintf_s(buf, "%s %s", nameText, state ? "Enabled" : "Disabled");
        const bool hov = !uiBlocked && (mouseX >= x && mouseX <= x + w && mouseY >= yPos && mouseY <= yPos + btnH);
        const bool act = hov && uiDown;
        const DWORD bgCol = act ? COL_BTN_ACT : (state ? (hov ? COL_DD_SEL_H : COL_DD_SEL) : (hov ? COL_BTN_H : COL_BTN));
        const DWORD borCol = hov ? D3DCOLOR_ARGB(255, 52, 54, 74) : (state ? COL_DD_SEL_B : COL_BORDER);
        DrawRoundedBox(pDevice, x, yPos, w, btnH, 3.0f * g_uiScale, bgCol, borCol);
        if (state)
        {
            DrawRoundedBox(pDevice, x + 4.0f * g_uiScale, yPos + 9.0f * g_uiScale,
                           3.0f * g_uiScale, btnH - 18.0f * g_uiScale, 1.5f * g_uiScale, COL_ACCENT, 0);
            MenuIcons::DrawIconCheck(pDevice, x + w - 20.0f * g_uiScale, yPos + btnH * 0.5f, COL_ACCENT, g_uiScale);
        }
        RECT rcText = { static_cast<LONG>(x + 26.0f * g_uiScale), static_cast<LONG>(yPos), static_cast<LONG>(x + w - 26.0f * g_uiScale), static_cast<LONG>(yPos + btnH) };
        if (s_pFont)
            s_pFont->DrawTextA(nullptr, buf, -1, &rcText, DT_CENTER | DT_VCENTER | DT_SINGLELINE, state ? COL_TEXT : COL_MUTED);
        yPos += btnH + gapY;
        return (hov && uiClicked);
    };

    auto DrawSnowyDropdown = [&](int ddId, const char* displayStr, int currentIdx, const std::vector<std::string>& items, float x, float w, float& yPos, bool hasIcon = false, bool hasSwatch = false, DWORD swatchColor = 0, const std::vector<DWORD>& itemSwatches = {}) {
        const bool isOpen = (g_activeDropdown.id == ddId);
        const bool hov = !uiBlocked && (mouseX >= x && mouseX <= x + w && mouseY >= yPos && mouseY <= yPos + btnH);
        const DWORD bgCol = (isOpen || hov) ? COL_BTN_H : COL_BTN;
        const DWORD borCol = isOpen ? COL_ACCENT : (hov ? D3DCOLOR_ARGB(255, 56, 58, 82) : COL_BORDER);

        DrawRoundedBox(pDevice, x, yPos, w, btnH, 3.0f * g_uiScale, bgCol, borCol);
        float textX = x + 14.0f * g_uiScale;
        if (hasIcon)
        {
            MenuIcons::DrawIconMap(pDevice, x + 24.0f * g_uiScale, yPos + btnH * 0.5f, COL_ACCENT);
            textX = x + 44.0f * g_uiScale;
        }
        else if (hasSwatch)
        {
            const float swH = 16.0f * g_uiScale;
            MenuIcons::DrawFilledBox(pDevice, x + 12.0f * g_uiScale, yPos + (btnH - swH) * 0.5f, swH, swH, (swatchColor & 0x00FFFFFF) | 0xFF000000);
            MenuIcons::DrawRectOutline(pDevice, x + 12.0f * g_uiScale, yPos + (btnH - swH) * 0.5f, swH, swH, 1.0f * g_uiScale, D3DCOLOR_ARGB(140, 255, 255, 255));
            textX = x + 38.0f * g_uiScale;
        }
        RECT rcDd = { static_cast<LONG>(textX), static_cast<LONG>(yPos), static_cast<LONG>(x + w - 30.0f * g_uiScale), static_cast<LONG>(yPos + btnH) };
        if (s_pFont && displayStr)
            s_pFont->DrawTextA(nullptr, displayStr, -1, &rcDd, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
        DrawDropdownTriangle(pDevice, x + w - 18.0f * g_uiScale, yPos + btnH * 0.5f, isOpen, COL_TEXT);

        if (!uiBlocked && hov && uiClicked)
        {
            g_activeDropdown.id = ddId;
            g_activeDropdown.x = x;
            g_activeDropdown.y = yPos + btnH + 2.0f * g_uiScale;
            g_activeDropdown.w = w;
            g_activeDropdown.selectedIdx = currentIdx;
            g_activeDropdown.items = items;
            g_activeDropdown.itemMeta.clear();
            g_activeDropdown.itemColors = itemSwatches;
        }
        yPos += btnH + gapY;
    };

    auto DrawSnowySlider = [&](int sliderId, const char* labelText, float minVal, float maxVal, float& val, const char* valFmt, float x, float w, float& yPos) -> bool {
        const float labelW = (std::min)(108.0f * g_uiScale, w * 0.45f);
        const float trackX = x + labelW;
        const float trackW = w - labelW;
        const float trackY = yPos;
        const float trackH = btnH;
        const float thumbW = 38.0f * g_uiScale;

        RECT rcName = { static_cast<LONG>(x + 4.0f * g_uiScale), static_cast<LONG>(yPos), static_cast<LONG>(x + labelW - 4.0f * g_uiScale), static_cast<LONG>(yPos + btnH) };
        if (s_pFont && labelText)
            s_pFont->DrawTextA(nullptr, labelText, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const bool inTrack = !uiBlocked && (mouseX >= trackX && mouseX <= trackX + trackW && mouseY >= trackY && mouseY <= trackY + trackH);
        if (inTrack && uiClicked && s_activeSlider == 0)
            s_activeSlider = sliderId;

        bool changed = false;
        if (s_activeSlider == sliderId)
        {
            if (uiDown)
            {
                float usableW = trackW - thumbW - 4.0f;
                float pct = (usableW > 1.0f) ? ((mouseX - (trackX + 2.0f) - thumbW * 0.5f) / usableW) : 0.0f;
                pct = std::clamp(pct, 0.0f, 1.0f);
                float newVal = minVal + pct * (maxVal - minVal);
                if (std::fabs(newVal - val) > 0.001f)
                {
                    val = newVal;
                    changed = true;
                }
            }
            else
            {
                s_activeSlider = 0;
                Config::Save();
                TriggerSavedToast();
            }
        }

        const bool thumbHov = inTrack || (s_activeSlider == sliderId);
        DrawRoundedBox(pDevice, trackX, trackY, trackW, trackH, 3.0f * g_uiScale, COL_BTN, thumbHov ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER);

        float t = (maxVal > minVal) ? std::clamp((val - minVal) / (maxVal - minVal), 0.0f, 1.0f) : 0.0f;
        float thumbX = trackX + 2.0f + t * (trackW - thumbW - 4.0f);
        DrawRoundedBox(pDevice, thumbX, trackY + 2.0f, thumbW, trackH - 4.0f, 2.0f * g_uiScale, thumbHov ? COL_THUMB_H : COL_THUMB, 0);

        char valBuf[32];
        sprintf_s(valBuf, valFmt, val);
        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(trackY), static_cast<LONG>(trackX + trackW), static_cast<LONG>(trackY + trackH) };
        if (s_pFont)
            s_pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        yPos += btnH + gapY;
        return changed;
    };

    // Single Shared Live Map & GPS Preview Box
    auto DrawLiveMapPreview = [&](float x, float w, float yPos) {
        const float s = g_uiScale;
        RECT rcCap = { static_cast<LONG>(x + 2.0f * s), static_cast<LONG>(yPos), static_cast<LONG>(x + w), static_cast<LONG>(yPos + 18.0f * s) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "PREVIEW", -1, &rcCap, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        const float pvW = w;
        const float pvX = x;
        const float pvY = yPos + 22.0f * s;

        DrawRoundedBox(pDevice, pvX, pvY, pvW, pvH, 3.0f * s, COL_PV_BG, COL_BORDER);

        const float sceneX = pvX + 1.0f;
        const float sceneY = pvY + 1.0f;
        const float sceneW = pvW - 2.0f;
        const float sceneH = pvH - 2.0f;

        const int previewStyle = std::clamp(Config::s_mapStyle, 0, 7);
        LoadPreviewTexture(pDevice, previewStyle);
        if (g_previewTex[previewStyle])
        {
            const DWORD mapAlpha = static_cast<DWORD>(Config::s_mapOpacity) & 0xFF;
            const DWORD mapDiffuse = (mapAlpha << 24) | 0x00FFFFFF;

            struct TexVert { float x, y, z, rhw; DWORD c; float u, v; };
            TexVert tv[4] = {
                { sceneX,          sceneY,          0.0f, 1.0f, mapDiffuse, 0.0f, 0.2f },
                { sceneX + sceneW, sceneY,          0.0f, 1.0f, mapDiffuse, 1.0f, 0.2f },
                { sceneX + sceneW, sceneY + sceneH, 0.0f, 1.0f, mapDiffuse, 1.0f, 0.8f },
                { sceneX,          sceneY + sceneH, 0.0f, 1.0f, mapDiffuse, 0.0f, 0.8f },
            };
            pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            pDevice->SetTexture(0, g_previewTex[previewStyle]);
            pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, tv, sizeof(TexVert));
            pDevice->SetTexture(0, nullptr);
            pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            pDevice->SetFVF(FVF_MENU2D);
        }

        // Subtle Coordinate Grid Lines
        for (int i = 1; i <= 6; ++i)
            DrawFilledRect(pDevice, sceneX + i * (sceneW / 7.0f), sceneY, 1.0f, sceneH, D3DCOLOR_ARGB(22, 255, 255, 255));
        for (int j = 1; j <= 2; ++j)
            DrawFilledRect(pDevice, sceneX, sceneY + j * (sceneH / 3.0f), sceneW, 1.0f, D3DCOLOR_ARGB(22, 255, 255, 255));

        // GPS Route Polyline
        const float lineWidth = Config::s_gpsLineWidth * s;
        const DWORD lineColor = (Config::s_gpsLineColor & 0x00FFFFFF) | 0xFF000000;
        const float x0 = sceneX + sceneW * 0.14f, y0 = sceneY + sceneH * 0.74f;
        const float x1 = sceneX + sceneW * 0.31f, y1 = sceneY + sceneH * 0.53f;
        const float x2 = sceneX + sceneW * 0.49f, y2 = sceneY + sceneH * 0.59f;
        const float x3 = sceneX + sceneW * 0.67f, y3 = sceneY + sceneH * 0.33f;
        const float x4 = sceneX + sceneW * 0.83f, y4 = sceneY + sceneH * 0.23f;

        DrawThickLine2D(pDevice, x0, y0, x1, y1, lineWidth, lineColor);
        DrawThickLine2D(pDevice, x1, y1, x2, y2, lineWidth, lineColor);
        DrawThickLine2D(pDevice, x2, y2, x3, y3, lineWidth, lineColor);
        DrawThickLine2D(pDevice, x3, y3, x4, y4, lineWidth, lineColor);

        // Destination Pin
        DrawCircleSolid(pDevice, x4, y4, 5.5f * s, D3DCOLOR_ARGB(255, 239, 68, 68));
        DrawCircleOutline(pDevice, x4, y4, 5.5f * s, D3DCOLOR_ARGB(255, 255, 255, 255));

        // Player Pointer (Classic SA Radar or Arrow)
        if (Config::s_playerIconType == 0 && g_previewPlayerTex)
        {
            const float hs = 9.5f * s;
            const float ang = 1.15f;
            const float cosA = cosf(ang);
            const float sinA = sinf(ang);
            auto rot = [&](float lx, float ly, float& rx, float& ry) {
                rx = x0 + (lx * cosA - ly * sinA);
                ry = y0 + (lx * sinA + ly * cosA);
            };
            float px0, py0, px1, py1, px2, py2, px3, py3;
            rot(-hs, -hs, px0, py0);
            rot( hs, -hs, px1, py1);
            rot( hs,  hs, px2, py2);
            rot(-hs,  hs, px3, py3);

            struct TexVert { float x, y, z, rhw; DWORD c; float u, v; };
            TexVert pv[4] = {
                { px0, py0, 0.0f, 1.0f, 0xFFFFFFFF, 0.0f, 0.0f },
                { px1, py1, 0.0f, 1.0f, 0xFFFFFFFF, 1.0f, 0.0f },
                { px2, py2, 0.0f, 1.0f, 0xFFFFFFFF, 1.0f, 1.0f },
                { px3, py3, 0.0f, 1.0f, 0xFFFFFFFF, 0.0f, 1.0f },
            };
            pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            pDevice->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            pDevice->SetTexture(0, g_previewPlayerTex);
            pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, pv, sizeof(TexVert));
            pDevice->SetTexture(0, nullptr);
            pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            pDevice->SetFVF(FVF_MENU2D);
        }
        else
        {
            const DWORD pCol = (Config::s_playerIconType == 0) ? D3DCOLOR_ARGB(255, 255, 255, 255) : Config::s_arrowColor;
            DrawPreviewDartArrow(pDevice, x0, y0, 9.5f * s, 1.15f, pCol);
        }

        // Route distance badge in top-right of preview
        if (Config::s_showGpsDistance)
        {
            const float bdW = 58.0f * s;
            const float bdH = 22.0f * s;
            const float bdX = sceneX + sceneW - bdW - 8.0f * s;
            const float bdY = sceneY + 8.0f * s;
            DrawRoundedBox(pDevice, bdX, bdY, bdW, bdH, 3.0f * s, D3DCOLOR_ARGB(220, 5, 5, 9), COL_BORDER);
            RECT rcBd = { static_cast<LONG>(bdX), static_cast<LONG>(bdY), static_cast<LONG>(bdX + bdW), static_cast<LONG>(bdY + bdH) };
            if (s_pSmallFont)
                s_pSmallFont->DrawTextA(nullptr, "1.2 km", -1, &rcBd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
        }
    };

    // ========================================================
    // SINGLE-PAGE VIEW — Left Permanent Mods Rail + 2-Column Map Settings
    // ========================================================
    {
        MenuIcons::DrawFilledBox(pDevice, winX + 1.0f, winY + titleBarH, winW - 2.0f, 1.0f, COL_BORDER);
        const float sepX = winX + padX + railW + splitGap;
        MenuIcons::DrawFilledBox(pDevice, sepX, winY + titleBarH + 1.0f, 1.0f, winH - titleBarH - 2.0f, COL_BORDER);

        const float secLabelY = winY + titleBarH + 8.0f * g_uiScale;
        const float rowsTopY = secLabelY + 22.0f * g_uiScale;
        const float rx = winX + padX;
        const float rightX = winX + rightAreaOffX;
        const float col1X = rightX;
        const float col2X = rightX + colW + colGap;

        bool railToggled = false;
        bool railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDevice, s_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, g_uiScale, railToggled, railBtnHovered);
        if (railToggled)
        {
            g_activeDropdown.id = 0;
            g_colorPickerOpen = false;
        }

        if (s_pSmallFont)
        {
            RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "MAP STYLE & PREVIEW", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

            RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "LIVE GPS & HOTKEY", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }

        const char* hoveredRailTip = (!uiBlocked && !g_dragging && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredRailTipCy = secLabelY + 9.0f * g_uiScale;

        // 1. Left Permanent Mods Rail (with collapsible More settings)
        const int railMaxRows = (std::max)(6, static_cast<int>(bodyH / (btnH + gapY)));
        auto drawIconMap = [](IDirect3DDevice9* d, int icon, float x, float y, DWORD c) {
            static const ModuriNav::ModuriTab kIconToTab[] = {
                ModuriNav::ModuriTab::Hud, ModuriNav::ModuriTab::Speedo, ModuriNav::ModuriTab::Map,
                ModuriNav::ModuriTab::Overwatch, ModuriNav::ModuriTab::Minimap, ModuriNav::ModuriTab::Dialogs,
                ModuriNav::ModuriTab::Grass, ModuriNav::ModuriTab::Fixes, ModuriNav::ModuriTab::ModManager,
                ModuriNav::ModuriTab::Neon, ModuriNav::ModuriTab::Borderless
            };
            ModuriNav::ModuriTab t = (icon >= 0 && icon <= 10) ? kIconToTab[icon] : ModuriNav::ModuriTab::Overwatch;
            DrawModIconByTab(d, t, x, y, c);
        };
        if (ModuriNav::DrawLeftRail(
                pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Map,
                rx, rowsTopY, railW, btnH, gapY, railMaxRows, railCollapsed,
                mouseX, mouseY, uiDown && !uiBlocked, uiClicked && !uiBlocked, g_uiScale,
                drawIconMap, SettingsMenu::Close, g_winPosX, g_winPosY,
                hoveredRailTip, hoveredRailTipCy))
        {
            finishAndExit();
            return;
        }

        // 2. Column 1: Map Style (4 rows) + Single Shared Live Preview
        float c1y = rowsTopY;

        const char* styleNames[] = { "Default Dark", "Classic SA", "3D Satellite", "Locations", "Transparent", "Dark Transp.", "Redesigned", "Winter" };
        const int curStyleIdx = std::clamp(Config::s_mapStyle, 0, 7);
        char styleDisp[64];
        sprintf_s(styleDisp, "Map style: %s", styleNames[curStyleIdx]);
        std::vector<std::string> styleItems = {
            styleNames[0], styleNames[1], styleNames[2], styleNames[3],
            styleNames[4], styleNames[5], styleNames[6], styleNames[7]
        };
        DrawSnowyDropdown(1, styleDisp, curStyleIdx, styleItems, col1X, colW, c1y);

        const auto& sizes = Config::GetMapSizePresets();
        int curSizeIdx = 0;
        std::vector<std::string> sizeItems;
        for (size_t s = 0; s < sizes.size(); ++s)
        {
            if (fabs(sizes[s] - Config::s_mapSizePercent) < 1.0f)
                curSizeIdx = static_cast<int>(s);
            char sBuf[32];
            sprintf_s(sBuf, "%.0f%%", sizes[s]);
            sizeItems.push_back(sBuf);
        }
        char scaleDisp[64];
        sprintf_s(scaleDisp, "Map scale: %.0f%%", Config::s_mapSizePercent);
        DrawSnowyDropdown(2, scaleDisp, curSizeIdx, sizeItems, col1X, colW, c1y);

        float curPct = std::clamp((Config::s_mapOpacity / 255.0f) * 100.0f, 10.0f, 100.0f);
        if (DrawSnowySlider(1, "Opacity", 10.0f, 100.0f, curPct, "%.0f%%", col1X, colW, c1y))
            Config::s_mapOpacity = std::clamp(static_cast<int>((curPct / 100.0f) * 255.0f + 0.5f), 26, 255);

        if (DrawSnowyToggle("Keep map opened", s_keepMapOpened, col1X, colW, c1y))
            s_keepMapOpened = !s_keepMapOpened;

        DrawLiveMapPreview(col1X, colW, c1y);

        // 3. Column 2: Live GPS & Hotkey (6 rows)
        float c2y = rowsTopY;

        const auto& colorPresets = Config::GetColorPresets();
        auto FormatColorName = [&](DWORD colVal, char* outBuf, size_t bufSz) {
            const int cr = (colVal >> 16) & 0xFF;
            const int cg = (colVal >> 8) & 0xFF;
            const int cb = colVal & 0xFF;
            for (const auto& cp : colorPresets)
            {
                DWORD pc = cp.color;
                if (((pc >> 16) & 0xFF) == cr && ((pc >> 8) & 0xFF) == cg && (pc & 0xFF) == cb)
                {
                    sprintf_s(outBuf, bufSz, "%s", cp.name);
                    return;
                }
            }
            sprintf_s(outBuf, bufSz, "#%02X%02X%02X", cr, cg, cb);
        };

        auto DrawSnowyColorPickerBtn = [&](int targetIdx, const char* labelPrefix, DWORD colVal, float x, float w, float& yPos) {
            char colName[32];
            FormatColorName(colVal, colName, sizeof(colName));
            char disp[80];
            sprintf_s(disp, "%s: %s", labelPrefix, colName);

            const bool isOpen = g_colorPickerOpen && (g_colorPickerTarget == targetIdx);
            const bool hov = (g_activeDropdown.id == 0) && !g_waitMouseRelease && (mouseX >= x && mouseX <= x + w && mouseY >= yPos && mouseY <= yPos + btnH);
            const DWORD bgCol = (isOpen || hov) ? COL_BTN_H : COL_BTN;
            const DWORD borCol = isOpen ? COL_ACCENT : (hov ? D3DCOLOR_ARGB(255, 56, 58, 82) : COL_BORDER);

            DrawRoundedBox(pDevice, x, yPos, w, btnH, 3.0f * g_uiScale, bgCol, borCol);
            const float swSz = 14.0f * g_uiScale;
            MenuIcons::DrawFilledBox(pDevice, x + 12.0f * g_uiScale, yPos + (btnH - swSz) * 0.5f, swSz, swSz, (colVal & 0x00FFFFFF) | 0xFF000000);
            MenuIcons::DrawRectOutline(pDevice, x + 12.0f * g_uiScale, yPos + (btnH - swSz) * 0.5f, swSz, swSz, 1.0f * g_uiScale, D3DCOLOR_ARGB(140, 255, 255, 255));
            RECT rcDisp = { static_cast<LONG>(x + 34.0f * g_uiScale), static_cast<LONG>(yPos), static_cast<LONG>(x + w - 30.0f * g_uiScale), static_cast<LONG>(yPos + btnH) };
            if (s_pFont)
                s_pFont->DrawTextA(nullptr, disp, -1, &rcDisp, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
            DrawDropdownTriangle(pDevice, x + w - 18.0f * g_uiScale, yPos + btnH * 0.5f, isOpen, COL_TEXT);

            if (hov && lmbClicked && g_activeDropdown.id == 0 && !g_dragging && s_resizingEdge == 0)
            {
                if (isOpen)
                {
                    g_colorPickerOpen = false;
                    g_draggingWheel = false;
                }
                else
                {
                    g_colorPickerOpen = true;
                    g_colorPickerTarget = targetIdx;
                    g_colorPickerX = x;
                    g_colorPickerY = yPos;
                    g_draggingWheel = false;
                }
            }
            yPos += btnH + gapY;
        };

        DrawSnowyColorPickerBtn(0, "Route color", Config::s_gpsLineColor, col2X, colW, c2y);

        const auto& widths = Config::GetLineWidthPresets();
        int curWidthIdx = 0;
        for (size_t w = 0; w < widths.size(); ++w)
        {
            if (fabs(widths[w] - Config::s_gpsLineWidth) < 0.5f)
                curWidthIdx = static_cast<int>(w);
        }
        char widthDisp[64];
        sprintf_s(widthDisp, "Line thickness: %.0f px", Config::s_gpsLineWidth);
        std::vector<std::string> widthItems = { "3 px", "6 px", "9 px", "12 px" };
        DrawSnowyDropdown(4, widthDisp, curWidthIdx, widthItems, col2X, colW, c2y);

        if (DrawSnowyToggle("Route distance", Config::s_showGpsDistance, col2X, colW, c2y))
        {
            Config::s_showGpsDistance = !Config::s_showGpsDistance;
            Config::Save();
            TriggerSavedToast();
        }

        const char* ptrNames[] = { "Classic SA Radar", "Arrow" };
        const int curPtrIdx = std::clamp(Config::s_playerIconType, 0, 1);
        char ptrDisp[64];
        sprintf_s(ptrDisp, "Pointer: %s", ptrNames[curPtrIdx]);
        std::vector<std::string> ptrItems = { ptrNames[0], ptrNames[1] };
        DrawSnowyDropdown(5, ptrDisp, curPtrIdx, ptrItems, col2X, colW, c2y);

        DrawSnowyColorPickerBtn(1, "Arrow color", Config::s_arrowColor, col2X, colW, c2y);

        char hkBuf[64];
        if (g_listeningForKey)
            sprintf_s(hkBuf, "Press a key...");
        else
            sprintf_s(hkBuf, "Hotkey : %s", GetKeyDisplayName(Config::s_mapKey).c_str());

        if (DrawSnowyButton(hkBuf, col2X, c2y, colW, btnH, g_listeningForKey))
            g_listeningForKey = !g_listeningForKey;

        const bool showTip = ModuriWelcome::IsTipEnabled(Config::GetIniPath().c_str());
        if (DrawSnowyToggle("Startup Chat Tip", showTip, col2X, colW, c2y))
        {
            ModuriWelcome::SetTipEnabled(!showTip, Config::GetIniPath().c_str());
            TriggerSavedToast();
        }

        // 4. Bottom Action Row + Footer
        const float actionY = rowsTopY + bodyH;
        if (DrawSnowyButton("Reset to Defaults", col1X, actionY, colW))
        {
            Config::ResetToDefaults();
            MapOverlay::ReloadMapTexture();
            g_activeDropdown.id = 0;
            g_colorPickerOpen = false;
            g_listeningForKey = false;
            TriggerSavedToast();
        }

        if (DrawSnowyButton("Close", col2X, actionY, colW))
        {
            Close();
            finishAndExit();
            return;
        }

        const float footY = winY + winH - 28.0f * g_uiScale;
        RECT rcFooter = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * g_uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /modmap  /mods", -1, &rcFooter, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * g_uiScale, hoveredRailTipCy, g_uiScale);
    }

    // ========================================================
    // FLOATING DROPDOWN POPUP (#ddlist)
    // ========================================================
    if (g_activeDropdown.id != 0 && !g_activeDropdown.items.empty())
    {
        const float itemH = 42.0f * g_uiScale;
        const float popupH = static_cast<float>(g_activeDropdown.items.size()) * itemH + 4.0f * g_uiScale;
        float popupY = g_activeDropdown.y;
        if (popupY + popupH > screenH - 10.0f)
            popupY = g_activeDropdown.y - btnH - popupH - 4.0f * g_uiScale;

        DrawRoundedBox(pDevice, g_activeDropdown.x + 3.0f * g_uiScale, popupY + 4.0f * g_uiScale, g_activeDropdown.w, popupH, 4.0f * g_uiScale, D3DCOLOR_ARGB(160, 0, 0, 0), 0);
        DrawRoundedBox(pDevice, g_activeDropdown.x, popupY, g_activeDropdown.w, popupH, 4.0f * g_uiScale, COL_BTN, COL_ACCENT);

        const bool dropdownJustOpened = (g_activeDropdown.id != 0 && g_activeDropdown.id != initialDropdownId);
        bool clickedItem = false;
        for (size_t k = 0; k < g_activeDropdown.items.size(); ++k)
        {
            const float iy = popupY + 2.0f * g_uiScale + static_cast<float>(k) * itemH;
            const bool itemHov = (mouseX >= g_activeDropdown.x + 2.0f * g_uiScale && mouseX <= g_activeDropdown.x + g_activeDropdown.w - 2.0f * g_uiScale &&
                                  mouseY >= iy && mouseY <= iy + itemH);
            const bool isSelected = (static_cast<int>(k) == g_activeDropdown.selectedIdx);
            const float rowX = g_activeDropdown.x + 4.0f * g_uiScale;
            const float rowW = g_activeDropdown.w - 8.0f * g_uiScale;
            const float rowY = iy + 2.0f * g_uiScale;
            const float rowH = itemH - 4.0f * g_uiScale;

            if (isSelected)
            {
                DrawRoundedBox(pDevice, rowX, rowY, rowW, rowH, 3.0f * g_uiScale,
                               itemHov ? COL_DD_SEL_H : COL_DD_SEL, 0);
                DrawRoundedBox(pDevice, rowX + 3.0f * g_uiScale, iy + 8.0f * g_uiScale,
                               3.0f * g_uiScale, itemH - 16.0f * g_uiScale, 1.5f * g_uiScale, COL_ACCENT, 0);
            }
            else if (itemHov)
            {
                DrawRoundedBox(pDevice, rowX, rowY, rowW, rowH, 3.0f * g_uiScale, COL_BTN_H, 0);
            }

            float itemTextX = g_activeDropdown.x + 16.0f * g_uiScale;
            if (g_activeDropdown.id == 100 && k < g_activeDropdown.itemMeta.size())
            {
                auto tid = static_cast<ModuriNav::ModuriTab>(g_activeDropdown.itemMeta[k]);
                DWORD icCol = isSelected ? COL_ACCENT : COL_MUTED;
                DrawModIconByTab(pDevice, tid, g_activeDropdown.x + 25.0f * g_uiScale, iy + itemH * 0.5f, icCol);
                itemTextX = g_activeDropdown.x + 44.0f * g_uiScale;
            }
            else if (k < g_activeDropdown.itemColors.size())
            {
                const float swH = 14.0f * g_uiScale;
                DWORD swCol = (g_activeDropdown.itemColors[k] & 0x00FFFFFF) | 0xFF000000;
                MenuIcons::DrawFilledBox(pDevice, g_activeDropdown.x + 15.0f * g_uiScale, iy + (itemH - swH) * 0.5f, swH, swH, swCol);
                MenuIcons::DrawRectOutline(pDevice, g_activeDropdown.x + 15.0f * g_uiScale, iy + (itemH - swH) * 0.5f, swH, swH, 1.0f * g_uiScale, D3DCOLOR_ARGB(140, 255, 255, 255));
                itemTextX = g_activeDropdown.x + 38.0f * g_uiScale;
            }

            RECT rcItem = {
                static_cast<LONG>(itemTextX),
                static_cast<LONG>(iy),
                static_cast<LONG>(g_activeDropdown.x + g_activeDropdown.w - 34.0f * g_uiScale),
                static_cast<LONG>(iy + itemH)
            };
            if (s_pFont)
                s_pFont->DrawTextA(nullptr, g_activeDropdown.items[k].c_str(), -1, &rcItem, DT_LEFT | DT_VCENTER | DT_SINGLELINE, (isSelected || itemHov) ? COL_TEXT : COL_DD_UNSEL);
            if (isSelected)
                MenuIcons::DrawIconCheck(pDevice, g_activeDropdown.x + g_activeDropdown.w - 20.0f * g_uiScale, iy + itemH * 0.5f, COL_ACCENT, g_uiScale);

            if (!dropdownJustOpened && itemHov && lmbClicked)
            {
                const int chosenId = g_activeDropdown.id;
                g_activeDropdown.id = 0;
                g_waitMouseRelease = true;
                ApplyDropdownChoice(chosenId, static_cast<int>(k));
                clickedItem = true;
                break;
            }
        }

        if (!dropdownJustOpened && lmbClicked && !clickedItem)
        {
            const bool insidePopup = (mouseX >= g_activeDropdown.x && mouseX <= g_activeDropdown.x + g_activeDropdown.w &&
                                      mouseY >= popupY && mouseY <= popupY + popupH);
            if (!insidePopup)
            {
                g_activeDropdown.id = 0;
                g_waitMouseRelease = true;
            }
        }
    }

    // ========================================================
    // POPUP: CIRCULAR HSV COLOR WHEEL + 8 PRESET DOTS
    // ========================================================
    if (g_colorPickerOpen)
    {
        const float s = g_uiScale;
        const bool colorPickerJustOpened = (!wasPickerOpen || g_colorPickerTarget != prevPickerTarget);
        const bool popClicked = lmbClicked && !colorPickerJustOpened;

        const float popW = 220.0f * s;
        const float popH = 220.0f * s;
        float popX = winX + winW + 8.0f * s;
        if (popX + popW > screenW - 8.0f)
            popX = winX - popW - 8.0f * s;
        if (popX < 8.0f)
            popX = winX + (winW - popW) * 0.5f;
        float popY = g_colorPickerY;
        if (popY + popH > screenH - 8.0f)
            popY = screenH - popH - 8.0f;

        DWORD& targetColor = (g_colorPickerTarget == 0) ? Config::s_gpsLineColor : Config::s_arrowColor;
        int& targetIndex   = (g_colorPickerTarget == 0) ? Config::s_lineColorIndex : Config::s_arrowColorIndex;
        const auto& colorPresets = Config::GetColorPresets();

        DrawRoundedBox(pDevice, popX + 4.0f * s, popY + 5.0f * s, popW, popH, 5.0f * s, D3DCOLOR_ARGB(160, 0, 0, 0), 0);
        DrawRoundedBox(pDevice, popX, popY, popW, popH, 5.0f * s, COL_BG, COL_ACCENT);

        const char* wheelTitle = (g_colorPickerTarget == 0) ? "ROUTE COLOR" : "ARROW COLOR";
        DrawTextString(s_pSmallFont, wheelTitle, popX + 12.0f * s, popY + 9.0f * s, 140.0f * s, 16.0f * s, COL_MUTED, DT_LEFT | DT_SINGLELINE);

        MenuIcons::DrawFilledBox(pDevice, popX + popW - 38.0f * s, popY + 9.0f * s, 26.0f * s, 14.0f * s, (targetColor & 0x00FFFFFF) | 0xFF000000);
        MenuIcons::DrawRectOutline(pDevice, popX + popW - 38.0f * s, popY + 9.0f * s, 26.0f * s, 14.0f * s, 1.0f * s, D3DCOLOR_ARGB(160, 255, 255, 255));

        const float wheelCx = popX + popW * 0.5f;
        const float wheelCy = popY + 86.0f * s;
        const float wheelR  = 56.0f * s;

        DrawColorWheelFan(pDevice, wheelCx, wheelCy, wheelR);
        DrawCircleOutline(pDevice, wheelCx, wheelCy, wheelR, COL_BORDER);

        const float cdx = mouseX - wheelCx;
        const float cdy = mouseY - wheelCy;
        const float cdist = sqrtf(cdx * cdx + cdy * cdy);

        if (popClicked && cdist <= wheelR + 2.0f * s)
            g_draggingWheel = true;
        if (lmbReleased)
        {
            if (g_draggingWheel)
                TriggerSavedToast();
            g_draggingWheel = false;
        }

        if (g_draggingWheel && lmbDown)
        {
            float ang = atan2f(cdy, cdx);
            if (ang < 0.0f) ang += 2.0f * 3.14159265f;
            float hue = ang / (2.0f * 3.14159265f);
            float sat = (std::min)(1.0f, cdist / wheelR);

            int nr, ng, nb;
            HsvToRgb(hue, sat, 1.0f, nr, ng, nb);
            targetColor = D3DCOLOR_ARGB(g_colorPickerTarget == 0 ? 240 : 255, nr, ng, nb);

            targetIndex = -1;
            for (size_t i = 0; i < colorPresets.size(); ++i)
            {
                DWORD pc = colorPresets[i].color;
                if (((pc >> 16) & 0xFF) == nr && ((pc >> 8) & 0xFF) == ng && (pc & 0xFF) == nb)
                {
                    targetIndex = static_cast<int>(i);
                    break;
                }
            }
            if (g_colorPickerTarget == 1)
                Config::s_playerIconType = 1;
            Config::Save();
        }

        // Crosshair ring at current HSV coordinates
        {
            const int tr = (targetColor >> 16) & 0xFF;
            const int tg = (targetColor >> 8) & 0xFF;
            const int tb = targetColor & 0xFF;
            float curHue = 0.0f, curSat = 0.0f;
            RgbToHueSat(tr, tg, tb, curHue, curSat);
            const float curAng = curHue * 2.0f * 3.14159265f;
            const float ringX = wheelCx + cosf(curAng) * (curSat * wheelR);
            const float ringY = wheelCy + sinf(curAng) * (curSat * wheelR);
            DrawCircleOutline(pDevice, ringX, ringY, 5.5f * s, D3DCOLOR_ARGB(255, 0, 0, 0));
            DrawCircleOutline(pDevice, ringX, ringY, 4.5f * s, D3DCOLOR_ARGB(255, 255, 255, 255));
        }

        // 8 Preset Color Dots below wheel
        const float dotRowY = popY + 154.0f * s;
        DrawTextString(s_pSmallFont, "PRESETS", popX + 12.0f * s, dotRowY, 150.0f * s, 14.0f * s, COL_MUTED, DT_LEFT | DT_SINGLELINE);

        const float dotSize = 18.0f * s;
        const float dotSpacing = 5.0f * s;
        const float dotsTotalW = static_cast<float>(colorPresets.size()) * dotSize + (colorPresets.size() > 0 ? static_cast<float>(colorPresets.size() - 1) * dotSpacing : 0.0f);
        const float dotsStartX = popX + (popW - dotsTotalW) * 0.5f;
        const float dotsY = dotRowY + 18.0f * s;

        for (size_t i = 0; i < colorPresets.size(); ++i)
        {
            const float dotX = dotsStartX + i * (dotSize + dotSpacing);
            const bool dotHover = (mouseX >= dotX && mouseX <= dotX + dotSize &&
                                   mouseY >= dotsY && mouseY <= dotsY + dotSize);

            MenuIcons::DrawFilledBox(pDevice, dotX, dotsY, dotSize, dotSize, (colorPresets[i].color & 0x00FFFFFF) | 0xFF000000);
            MenuIcons::DrawRectOutline(pDevice, dotX, dotsY, dotSize, dotSize, 1.0f * s, dotHover ? COL_ACCENT : D3DCOLOR_ARGB(200, 0, 0, 0));

            if (dotHover && popClicked)
            {
                targetColor = colorPresets[i].color;
                targetIndex = static_cast<int>(i);
                if (g_colorPickerTarget == 1)
                    Config::s_playerIconType = 1;
                Config::Save();
                TriggerSavedToast();
            }
        }

        const bool insidePopup = (mouseX >= popX && mouseX <= popX + popW && mouseY >= popY && mouseY <= popY + popH);
        const bool insideBtn   = (mouseX >= g_colorPickerX && mouseX <= g_colorPickerX + colW && mouseY >= g_colorPickerY && mouseY <= g_colorPickerY + btnH);
        if (popClicked && !insidePopup && !insideBtn)
        {
            g_colorPickerOpen = false;
            g_draggingWheel = false;
            g_waitMouseRelease = true;
        }
    }

    // ========================================================
    // SAVED TOAST (#toast)
    // ========================================================
    const DWORD nowTick = GetTickCount();
    if (g_savedToastTick != 0 && (nowTick - g_savedToastTick < 950))
    {
        const float tW = 100.0f * g_uiScale;
        const float tH = 32.0f * g_uiScale;
        const float tX = (screenW - tW) * 0.5f;
        const float tY = screenH - 46.0f * g_uiScale;
        DrawRoundedBox(pDevice, tX, tY, tW, tH, 4.0f * g_uiScale, COL_BTN_H, COL_ACCENT);
        DrawTextString(s_pSmallFont, "Saved", tX, tY + 5.0f * g_uiScale, tW, 18.0f * g_uiScale, COL_TEXT, DT_CENTER | DT_SINGLELINE);
    }

    DrawCursor(pDevice, mouseX, mouseY);

    finishAndExit();
}
