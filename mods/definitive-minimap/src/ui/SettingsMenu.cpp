#include "pch.h"
#include "SettingsMenu.h"
#include "Config.h"
#include "SampUtils.h"
#include "../../../../shared/EmbeddedInterFont.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "GpsRender.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <string>

// Global styling constants (MODURI.RO design system)
namespace
{
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(255, 11, 11, 18);   // #0B0B12 Base dialog BG
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);   // #23232F Outer border
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);      // #050509 Normal button
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);   // #15151F Button hover
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 26, 26, 38);   // #1A1A26 Button active (pressed)
    constexpr DWORD COL_ACCENT    = D3DCOLOR_ARGB(255, 139, 92, 246); // #8B5CF6 Purple accent
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240);// #E8E8F0 Primary text
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176);// #9A9AB0 Secondary text
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);   // #3B3B5E Slider thumb
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 78, 78, 122);  // #4E4E7A Slider thumb hover
    constexpr DWORD COL_DD_SEL    = D3DCOLOR_ARGB(255, 21, 21, 30);   // #15151E Selected / Active card fill
    constexpr DWORD COL_DD_SEL_H  = D3DCOLOR_ARGB(255, 29, 29, 42);   // #1D1D2A Selected / Active card hover
    constexpr DWORD COL_DD_SEL_B  = D3DCOLOR_ARGB(255, 46, 48, 68);   // #2E3044 Clean neutral active border
    constexpr DWORD COL_DD_UNSEL  = D3DCOLOR_ARGB(255, 168, 174, 196);// #A8AEC4 Unselected DD text
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(120, 0, 0, 0);       // Soft shadow

    struct MenuVertex2D
    {
        float x, y, z, rhw;
        DWORD color;
    };
    constexpr DWORD FVF_MENU2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE);

    // SettingsMenu static members are defined below outside namespace
    bool g_fontRegistered = false;
    bool g_sampCmdRegistered = false;

    DWORD g_openTick = 0;
    DWORD g_lastActionTick = 0;
    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;
    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;

    std::string g_toastText;
    DWORD g_toastTick = 0;

    void ShowToast(const char* text)
    {
        g_toastText = text ? text : "";
        g_toastTick = GetTickCount();
    }

    struct DropdownItem
    {
        std::string label;
        int valueTag = 0;
        bool hasSwatch = false;
        DWORD swatchColor = 0;
        int modIconType = -1;
    };

    struct ActiveDropdown
    {
        int id = 0;
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        int selectedIdx = 0;
        std::vector<DropdownItem> items;
    } g_activeDropdown;

    bool g_colorPickerOpen = false;
    float g_colorPickerX = 0.0f;
    float g_colorPickerY = 0.0f;
    bool g_draggingWheel = false;

    struct BorderColorPreset
    {
        const char* nameEn;
        const char* nameRo;
        int r, g, b;
    };

    const BorderColorPreset kBorderPresets[] = {
        { "White",    "Alb",        255, 255, 255 },
        { "Cyan",     "Cian",        34, 211, 238 },
        { "Purple",   "Mov",        139,  92, 246 },
        { "Lime",     "Verde",      163, 230,  53 },
        { "Gold",     "Auriu",      245, 158,  11 },
        { "Red",      "Rosu",       239,  68,  68 },
        { "Orange",   "Portocaliu", 251, 146,  60 },
        { "Dark",     "Gri",         55,  65,  81 }
    };
    constexpr int kBorderPresetCount = sizeof(kBorderPresets) / sizeof(kBorderPresets[0]);

    void FormatColorName(int r, int g, int b, bool ro, char* outBuf, size_t bufSz)
    {
        for (int i = 0; i < kBorderPresetCount; ++i)
        {
            if (kBorderPresets[i].r == r && kBorderPresets[i].g == g && kBorderPresets[i].b == b)
            {
                sprintf_s(outBuf, bufSz, "%s", ro ? kBorderPresets[i].nameRo : kBorderPresets[i].nameEn);
                return;
            }
        }
        sprintf_s(outBuf, bufSz, "#%02X%02X%02X", r, g, b);
    }

    void RgbToHueSat(int r, int g, int b, float& outHue, float& outSat)
    {
        const float rf = r / 255.0f;
        const float gf = g / 255.0f;
        const float bf = b / 255.0f;
        const float maxC = (rf > gf) ? ((rf > bf) ? rf : bf) : ((gf > bf) ? gf : bf);
        const float minC = (rf < gf) ? ((rf < bf) ? rf : bf) : ((gf < bf) ? gf : bf);
        const float delta = maxC - minC;

        outSat = (maxC > 1e-4f) ? (delta / maxC) : 0.0f;
        if (delta < 1e-4f)
        {
            outHue = 0.0f;
            return;
        }

        if (rf >= maxC)
            outHue = (gf - bf) / delta;
        else if (gf >= maxC)
            outHue = 2.0f + (bf - rf) / delta;
        else
            outHue = 4.0f + (rf - gf) / delta;

        outHue /= 6.0f;
        if (outHue < 0.0f) outHue += 1.0f;
    }

    void HsvToRgb(float h, float s, float v, int& outR, int& outG, int& outB)
    {
        if (s <= 0.001f)
        {
            int val = static_cast<int>(v * 255.0f);
            outR = outG = outB = val;
            return;
        }

        h = h - floorf(h);
        float sector = h * 6.0f;
        int i = static_cast<int>(sector);
        float f = sector - i;
        float p = v * (1.0f - s);
        float q = v * (1.0f - s * f);
        float t = v * (1.0f - s * (1.0f - f));

        float rf = 0.0f, gf = 0.0f, bf = 0.0f;
        switch (i % 6)
        {
        case 0: rf = v; gf = t; bf = p; break;
        case 1: rf = q; gf = v; bf = p; break;
        case 2: rf = p; gf = v; bf = t; break;
        case 3: rf = p; gf = q; bf = v; break;
        case 4: rf = t; gf = p; bf = v; break;
        case 5: rf = v; gf = p; bf = q; break;
        }

        outR = static_cast<int>(rf * 255.0f + 0.5f);
        outG = static_cast<int>(gf * 255.0f + 0.5f);
        outB = static_cast<int>(bf * 255.0f + 0.5f);
    }

    void DrawColorWheelFan(IDirect3DDevice9* pDevice, float cx, float cy, float radius)
    {
        if (!pDevice || radius <= 0.0f) return;
        constexpr int segs = 48;
        MenuVertex2D verts[segs + 2];
        verts[0] = { cx, cy, 0.0f, 1.0f, D3DCOLOR_ARGB(255, 255, 255, 255) };

        for (int i = 0; i <= segs; ++i)
        {
            float ang = (static_cast<float>(i) / static_cast<float>(segs)) * 2.0f * 3.14159265f;
            float hue = static_cast<float>(i) / static_cast<float>(segs);
            int r, g, b;
            HsvToRgb(hue, 1.0f, 1.0f, r, g, b);
            verts[i + 1] = {
                cx + cosf(ang) * radius,
                cy + sinf(ang) * radius,
                0.0f, 1.0f,
                D3DCOLOR_ARGB(255, r, g, b)
            };
        }

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, segs, verts, sizeof(MenuVertex2D));
    }

    void DrawCircleOutline(IDirect3DDevice9* pDevice, float cx, float cy, float radius, DWORD color)
    {
        if (!pDevice || radius <= 0.0f) return;
        constexpr int segs = 40;
        MenuVertex2D verts[segs + 1];
        for (int i = 0; i <= segs; ++i)
        {
            float ang = (static_cast<float>(i) / static_cast<float>(segs)) * 2.0f * 3.14159265f;
            verts[i] = { cx + cosf(ang) * radius, cy + sinf(ang) * radius, 0.0f, 1.0f, color };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_LINESTRIP, segs, verts, sizeof(MenuVertex2D));
    }

    void ApplyDropdownChoice(int dropdownId, int idx, const DropdownItem& item)
    {
        (void)idx;
        switch (dropdownId)
        {
        case 1: // Radar Shape
            RadarConfig::SetRadarShape(static_cast<RadarConfig::RadarShape>(item.valueTag));
            ShowToast("Saved");
            break;
        case 2: // Map Style
            RadarConfig::SetMapStyle(static_cast<RadarConfig::MapStyle>(item.valueTag));
            ShowToast("Saved");
            break;
        case 9: // Mod Selector
            {
                auto targetTab = static_cast<ModuriNav::ModuriTab>(item.valueTag);
                if (targetTab != ModuriNav::ModuriTab::Minimap)
                {
                    ModuriNav::SwitchTo(targetTab, ModuriNav::ModuriTab::Minimap, SettingsMenu::Close, g_winPosX, g_winPosY);
                }
            }
            break;
        default:
            break;
        }
    }

    void DrawRoundedRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f) return;
        r = std::min(r, std::min(w * 0.5f, h * 0.5f));
        if (r <= 0.5f)
        {
            MenuIcons::DrawFilledBox(pDevice, x, y, w, h, color);
            return;
        }

        constexpr int segs = 6;
        std::vector<MenuVertex2D> verts;
        verts.reserve((segs + 1) * 4 + 2);
        verts.push_back({ x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, color });

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;

        auto addCorner = [&](float cx, float cy, float startAng) {
            for (int i = 0; i <= segs; ++i)
            {
                float a = startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                verts.push_back({ cx + cosf(a) * r, cy + sinf(a) * r, 0.0f, 1.0f, color });
            }
        };

        addCorner(x + w - r, y + r,     -halfPi);
        addCorner(x + w - r, y + h - r, 0.0f);
        addCorner(x + r,     y + h - r, halfPi);
        addCorner(x + r,     y + r,     pi);
        verts.push_back(verts[1]);

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(verts.size() - 2), verts.data(), sizeof(MenuVertex2D));
    }

    void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, float thickness, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
        r = std::min(r, std::min(w * 0.5f, h * 0.5f));
        constexpr int segs = 6;
        const int totalPts = (segs + 1) * 4;
        std::vector<MenuVertex2D> verts((totalPts + 1) * 2);

        const float pi = 3.14159265f;
        const float halfPi = pi * 0.5f;
        const float rIn = std::max(0.0f, r - thickness);

        struct Corner { float cxOut, cyOut, cxIn, cyIn, startAng; };
        Corner corners[4] = {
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
                float a = corners[c].startAng + (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                float ca = cosf(a);
                float sa = sinf(a);
                verts[idx * 2 + 0] = { corners[c].cxOut + ca * r,   corners[c].cyOut + sa * r,   0.0f, 1.0f, color };
                verts[idx * 2 + 1] = { corners[c].cxIn  + ca * rIn, corners[c].cyIn  + sa * rIn, 0.0f, 1.0f, color };
                ++idx;
            }
        }
        verts[idx * 2 + 0] = verts[0];
        verts[idx * 2 + 1] = verts[1];

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(verts.size() - 2), verts.data(), sizeof(MenuVertex2D));
    }

    void DrawModIconByType(IDirect3DDevice9* pDevice, int iconType, float cx, float cy, DWORD col)
    {
        if (iconType == 0) MenuIcons::DrawIconHUD(pDevice, cx, cy, col);
        else if (iconType == 1) MenuIcons::DrawIconGauge(pDevice, cx, cy, col);
        else if (iconType == 2) MenuIcons::DrawIconMap(pDevice, cx, cy, col);
        else if (iconType == 3) MenuIcons::DrawIconCrosshair(pDevice, cx, cy, col);
        else if (iconType == 4) MenuIcons::DrawIconRadar(pDevice, cx, cy, col);
        else if (iconType == 5) MenuIcons::DrawIconDialogs(pDevice, cx, cy, col);
        else if (iconType == 6) MenuIcons::DrawIconGrass(pDevice, cx, cy, col);
        else if (iconType == 7) MenuIcons::DrawIconFixes(pDevice, cx, cy, col);
        else if (iconType == 8) MenuIcons::DrawIconModManager(pDevice, cx, cy, col);
        else if (iconType == 9) MenuIcons::DrawIconNeon(pDevice, cx, cy, col);
        else if (iconType == 10) MenuIcons::DrawIconBorderless(pDevice, cx, cy, col);
    }

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked, float uiScale = 1.0f)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (pFont && text)
        {
            if (text[0] == '<' && text[1] == '-' && text[2] == ' ')
            {
                const char* cleanText = text + 3;
                RECT rcCalc = { 0, 0, 0, 0 };
                pFont->DrawTextA(nullptr, cleanText, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
                const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
                const float arrowW = 14.0f * uiScale;
                const float arrowGap = 9.0f * uiScale;
                const float startX = x + (w - (arrowW + arrowGap + textW)) * 0.5f;
                const float arrowCy = y + h * 0.5f;

                MenuIcons::DrawThickLine(pDevice, startX + 0.5f, arrowCy, startX + arrowW, arrowCy, 1.6f * uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy + 0.3f, startX + 5.5f * uiScale, arrowCy - 5.0f * uiScale, 1.6f * uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy - 0.3f, startX + 5.5f * uiScale, arrowCy + 5.0f * uiScale, 1.6f * uiScale, COL_TEXT);

                RECT rc = { static_cast<LONG>(startX + arrowW + arrowGap), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
                pFont->DrawTextA(nullptr, cleanText, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
            else
            {
                RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
                pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
        }
        return (hovered && uiClicked);
    }

    bool DrawSnowyToggle(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label, bool state, float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked, float uiScale = 1.0f)
    {
        const bool ro = false;
        char fullText[128];
        if (ro)
            sprintf_s(fullText, "%s : %s", label, state ? "Activ" : "Dezactivat");
        else
            sprintf_s(fullText, "%s %s", label, state ? "Enabled" : "Disabled");

        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (state ? (hovered ? COL_DD_SEL_H : COL_DD_SEL) : (hovered ? COL_BTN_H : COL_BTN));
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : (state ? COL_DD_SEL_B : COL_BORDER);
        const float rad = 3.0f * uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (state)
        {
            DrawRoundedRect(pDevice, x + 4.0f * uiScale, y + 9.0f * uiScale, 3.0f * uiScale, h - 18.0f * uiScale, 1.5f * uiScale, COL_ACCENT);
            MenuIcons::DrawIconCheck(pDevice, x + w - 20.0f * uiScale, y + h * 0.5f, COL_ACCENT, uiScale);
        }

        RECT rc = { static_cast<LONG>(x + 26.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(x + w - 26.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, fullText, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, state ? COL_TEXT : COL_MUTED);
        return (hovered && uiClicked);
    }

    bool DrawSnowyDropdown(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* curText, float x, float y, float w, float h, bool isOpen, float mouseX, float mouseY, bool lmbDown, bool uiClicked, bool hasSwatch = false, DWORD swatchCol = 0, int modIconType = -1, float uiScale = 1.0f)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : ((hovered || isOpen) ? COL_BTN_H : COL_BTN);
        const DWORD borCol = isOpen ? COL_ACCENT : (hovered ? D3DCOLOR_ARGB(255, 56, 58, 82) : COL_BORDER);
        const float rad = 3.0f * uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        float textLeft = x + 12.0f * uiScale;
        if (hasSwatch)
        {
            const float swH = 16.0f * uiScale;
            DrawRoundedRect(pDevice, x + 12.0f * uiScale, y + (h - swH) * 0.5f, swH, swH, 2.0f * uiScale, (swatchCol & 0x00FFFFFF) | 0xFF000000);
            DrawRoundedBorder(pDevice, x + 12.0f * uiScale, y + (h - swH) * 0.5f, swH, swH, 2.0f * uiScale, 1.0f * uiScale, D3DCOLOR_ARGB(180, 0, 0, 0));
            textLeft = x + 36.0f * uiScale;
        }
        else if (modIconType >= 0)
        {
            DrawModIconByType(pDevice, modIconType, x + 24.0f * uiScale, y + h * 0.5f, COL_ACCENT);
            textLeft = x + 44.0f * uiScale;
        }

        RECT rc = { static_cast<LONG>(textLeft), static_cast<LONG>(y), static_cast<LONG>(x + w - 32.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont && curText)
            pFont->DrawTextA(nullptr, curText, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float triCx = x + w - 18.0f * uiScale;
        const float triCy = y + h * 0.5f;
        const float triSz = 5.0f * uiScale;
        MenuVertex2D tri[3];
        if (isOpen)
        {
            tri[0] = { triCx,         triCy - triSz,        0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + triSz, triCy + triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx - triSz, triCy + triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
        }
        else
        {
            tri[0] = { triCx - triSz, triCy - triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + triSz, triCy - triSz * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx,         triCy + triSz,        0.0f, 1.0f, COL_TEXT };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(MenuVertex2D));
        return (hovered && uiClicked);
    }

    bool DrawSnowySlider(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name, float x, float y, float w, float h, float minVal, float maxVal, float& val, const char* formatStr, float mouseX, float mouseY, bool lmbDown, bool lmbClicked, int sliderId, float uiScale = 1.0f)
    {
        float labelW = 114.0f * uiScale;
        if (pFont && name)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, name, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            labelW = (std::max)(labelW, textW + 8.0f * uiScale);
        }
        labelW = (std::min)(labelW, w * 0.46f);

        RECT rcName = { static_cast<LONG>(x + 4.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(x + labelW - 4.0f * uiScale), static_cast<LONG>(y + h) };
        if (pFont && name)
            pFont->DrawTextA(nullptr, name, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float trackX = x + labelW;
        const float trackW = w - labelW;
        const float trackH = h;
        const float trackY = y;
        const float thumbW = 38.0f * uiScale;

        const bool hovered = (mouseX >= trackX && mouseX <= trackX + trackW && mouseY >= trackY && mouseY <= trackY + trackH);
        static int s_activeSlider = 0;
        if (hovered && lmbClicked && s_activeSlider == 0)
            s_activeSlider = sliderId;

        bool changed = false;
        if (s_activeSlider == sliderId)
        {
            if (lmbDown)
            {
                const float usableW = trackW - thumbW;
                float pct = (usableW > 0.0f) ? ((mouseX - (trackX + thumbW * 0.5f)) / usableW) : 0.0f;
                pct = std::clamp(pct, 0.0f, 1.0f);
                float newVal = minVal + pct * (maxVal - minVal);
                if (fabs(newVal - val) > 0.001f)
                {
                    val = newVal;
                    changed = true;
                }
            }
            else
            {
                s_activeSlider = 0;
                RadarConfig::Save();
                ShowToast("Saved");
            }
        }

        const bool isActive = (s_activeSlider == sliderId);
        const DWORD trackBor = (hovered || isActive) ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;
        DrawRoundedRect(pDevice, trackX, trackY, trackW, trackH, rad, COL_BTN);
        DrawRoundedBorder(pDevice, trackX, trackY, trackW, trackH, rad, 1.0f * uiScale, trackBor);

        const float t = std::clamp((val - minVal) / (maxVal - minVal), 0.0f, 1.0f);
        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        const float thumbY = trackY + 1.0f;
        const float thumbH = trackH - 2.0f;
        DrawRoundedRect(pDevice, thumbX, thumbY, thumbW, thumbH, 2.0f * uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        char valBuf[32];
        sprintf_s(valBuf, formatStr, val);
        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(trackY), static_cast<LONG>(trackX + trackW), static_cast<LONG>(trackY + trackH) };
        if (pFont)
            pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        return changed;
    }

    void DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy, float uiScale = 1.0f)
    {
        if (!pDevice) return;
        const float s = std::clamp(uiScale, 0.85f, 2.2f);
        auto DrawArrowPoly = [&](float ox, float oy, DWORD color) {
            MenuVertex2D verts[12] = {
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
            pDevice->SetTexture(0, nullptr);
            pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            pDevice->SetFVF(FVF_MENU2D);
            pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, verts, sizeof(MenuVertex2D));
        };
        DrawArrowPoly(cx + 1.0f, cy + 1.0f, D3DCOLOR_ARGB(120, 0, 0, 0));
        DrawArrowPoly(cx - 1.0f, cy,        D3DCOLOR_ARGB(255, 0, 0, 0));
        DrawArrowPoly(cx + 1.0f, cy,        D3DCOLOR_ARGB(255, 0, 0, 0));
        DrawArrowPoly(cx,        cy - 1.0f, D3DCOLOR_ARGB(255, 0, 0, 0));
        DrawArrowPoly(cx,        cy + 1.0f, D3DCOLOR_ARGB(255, 0, 0, 0));
        DrawArrowPoly(cx + 0.0f, cy + 0.0f, D3DCOLOR_ARGB(255, 235, 235, 240));
    }

    void CmdMinimap(const char* param)
    {
        if (SettingsMenu::IsOpen())
        {
            SettingsMenu::Close();
        }
        else
        {
            ModuriNav::CloseAnyOpenMenu();
            SettingsMenu::Open();
        }
    }

    void TryRegisterSampCommand()
    {
        SampUtils::ProcessChatCommands();
        if (g_sampCmdRegistered)
            return;
        if (!SampUtils::IsSampAvailable())
            return;

        SampUtils::RegisterChatCommand("modminimap", CmdMinimap);
        SampUtils::RegisterChatCommand("minimapmod", CmdMinimap);
        SampUtils::RegisterChatCommand("defminimap", CmdMinimap);
        SampUtils::RegisterChatCommand("harta3d", CmdMinimap);
        SampUtils::RegisterChatCommand("map3d", CmdMinimap);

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

bool SettingsMenu::s_isOpen = false;
int SettingsMenu::s_activeCategory = 0;
ID3DXFont* SettingsMenu::s_pFont = nullptr;
ID3DXFont* SettingsMenu::s_pTitleFont = nullptr;
ID3DXFont* SettingsMenu::s_pSmallFont = nullptr;

void SettingsMenu::Initialize()
{
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
    if (s_isOpen)
    {
        SampUtils::ToggleCursor(false);
    }
    ReleaseFonts();
    s_isOpen = false;
}

void SettingsMenu::Toggle()
{
    if (s_isOpen)
        Close();
    else
        Open();
}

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
    g_openTick = GetTickCount();
    s_isOpen = true;
    s_activeCategory = 0;
    g_colorPickerOpen = false;
    g_draggingWheel = false;
    SampUtils::ToggleCursor(true);
    while (ShowCursor(TRUE) < 0);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    if (s_isOpen)
    {
        s_isOpen = false;
        SampUtils::ToggleCursor(false);
        while (ShowCursor(FALSE) >= 0);
        g_dragging = false;
        g_activeDropdown.id = 0;
        g_colorPickerOpen = false;
        g_draggingWheel = false;
        CPad* pad = CPad::GetPad(0);
        if (pad)
        {
            pad->DisablePlayerControls = 0;
            CPad::ClearMouseHistory();
        }
        SampUtils::FreezeGameControls(false);
    }
}

bool SettingsMenu::IsOpen()
{
    return s_isOpen;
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

extern "C" __declspec(dllexport) void Moduri_OpenMinimapSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseMinimapSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsMinimapSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice) return;

    if (!g_fontRegistered)
    {
        g_fontRegistered = ModuriFont::EnsureInterLoaded();
    }

    const int targetMainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
    const int targetTitleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
    const int targetSmallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);

    static int s_curFontH = 0;
    if (s_pFont && s_curFontH != targetMainH)
    {
        ReleaseFonts();
    }
    s_curFontH = targetMainH;

    const char* fontFace = g_fontRegistered ? "Inter" : "Segoe UI";
    if (!s_pFont)
    {
        D3DXCreateFontA(pDevice, targetMainH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontFace, &s_pFont);
        if (!s_pFont)
            D3DXCreateFontA(pDevice, targetMainH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                "Segoe UI", &s_pFont);
    }
    if (!s_pTitleFont)
    {
        D3DXCreateFontA(pDevice, targetTitleH, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontFace, &s_pTitleFont);
        if (!s_pTitleFont)
            D3DXCreateFontA(pDevice, targetTitleH, 0, FW_SEMIBOLD, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                "Segoe UI", &s_pTitleFont);
    }
    if (!s_pSmallFont)
    {
        D3DXCreateFontA(pDevice, targetSmallH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
            OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
            fontFace, &s_pSmallFont);
        if (!s_pSmallFont)
            D3DXCreateFontA(pDevice, targetSmallH, 0, FW_NORMAL, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                "Segoe UI", &s_pSmallFont);
    }
}

void SettingsMenu::ReleaseFonts()
{
    if (s_pFont)      { s_pFont->Release();      s_pFont = nullptr; }
    if (s_pTitleFont) { s_pTitleFont->Release(); s_pTitleFont = nullptr; }
    if (s_pSmallFont) { s_pSmallFont->Release(); s_pSmallFont = nullptr; }
}

static IDirect3DStateBlock9* s_pMenuSB = nullptr;
static IDirect3DDevice9*     s_menuSbDev = nullptr;

void SettingsMenu::OnLostDevice()
{
    if (s_pMenuSB) { s_pMenuSB->Release(); s_pMenuSB = nullptr; }
    s_menuSbDev = nullptr;
    if (s_pFont)      s_pFont->OnLostDevice();
    if (s_pTitleFont) s_pTitleFont->OnLostDevice();
    if (s_pSmallFont) s_pSmallFont->OnLostDevice();
}

void SettingsMenu::OnResetDevice()
{
    if (s_pFont)      s_pFont->OnResetDevice();
    if (s_pTitleFont) s_pTitleFont->OnResetDevice();
    if (s_pSmallFont) s_pSmallFont->OnResetDevice();
}

void SettingsMenu::Process()
{
    TryRegisterSampCommand();
    ModuriWelcome::Update(RadarConfig::GetIniPath().c_str());
    const DWORD now = GetTickCount();
    if (!s_isOpen)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        if (g_activeDropdown.id != 0)
        {
            g_activeDropdown.id = 0;
        }
        else if (g_colorPickerOpen)
        {
            g_colorPickerOpen = false;
            g_draggingWheel = false;
        }
        else
        {
            Close();
        }
        return;
    }

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
    CPad* pad = CPad::GetPad(0);
    if (pad)
    {
        pad->DisablePlayerControls = 1;
    }
    CPad::NewMouseControllerState.x = 0.0f;
    CPad::NewMouseControllerState.y = 0.0f;
    CPad::NewMouseControllerState.z = 0.0f;
    CPad::NewMouseControllerState.lmb = 0;
    CPad::NewMouseControllerState.rmb = 0;
    CPad::ClearMouseHistory();
}

void SettingsMenu::Render()
{
    if (!s_isOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (pDevice)
    {
        Render(pDevice);
    }
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    if (!s_isOpen || !pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);

    const float baseScreenH = 1080.0f;
    const float uiScale = std::clamp(screenH / baseScreenH, 0.65f, 3.5f);

    EnsureFonts(pDevice, uiScale);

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

    auto cleanupAndExit = [&]() {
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

    D3DVIEWPORT9 screenVp = { 0, 0, static_cast<DWORD>(screenW), static_cast<DWORD>(screenH), 0.0f, 1.0f };
    pDevice->SetViewport(&screenVp);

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
    HWND hGameWnd = RsGlobal.ps ? RsGlobal.ps->window : GetActiveWindow();
    if (hGameWnd)
        ScreenToClient(hGameWnd, &pt);
    RECT clientRect{};
    if (hGameWnd)
        GetClientRect(hGameWnd, &clientRect);
    const float clientW = static_cast<float>(clientRect.right - clientRect.left);
    const float clientH = static_cast<float>(clientRect.bottom - clientRect.top);
    const float scaleX = (clientW > 0.0f) ? (screenW / clientW) : 1.0f;
    const float scaleY = (clientH > 0.0f) ? (screenH / clientH) : 1.0f;
    const float mouseX = static_cast<float>(pt.x) * scaleX;
    const float mouseY = static_cast<float>(pt.y) * scaleY;

    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    static bool s_lmbWasDown = true;
    const bool justOpened = (GetTickCount() - g_openTick < 250);
    const bool lmbClicked = lmbDown && !s_lmbWasDown && !justOpened;
    const bool lmbReleased = !lmbDown && s_lmbWasDown;
    s_lmbWasDown = lmbDown;

    struct ModRailEntry { ModuriNav::ModuriTab tab; const char* name; int icon; };
    const ModRailEntry allModEntries[12] = {
        { ModuriNav::ModuriTab::Hud,       "Card HUD",     0 },
        { ModuriNav::ModuriTab::Minimap,   "Minimap (3D)", 4 },
        { ModuriNav::ModuriTab::Speedo,    "Speedometer",  1 },
        { ModuriNav::ModuriTab::Map,       "Map (M)",      2 },
        { ModuriNav::ModuriTab::Overwatch, "Overwatch",    3 },
        { ModuriNav::ModuriTab::Dialogs,   "Dialogs",      5 },
        { ModuriNav::ModuriTab::Grass,     "3D Grass",     6 },
        { ModuriNav::ModuriTab::Fixes,      "Police Lights", 7 },
        { ModuriNav::ModuriTab::Neon,       "Neon Lights",   9 },
        { ModuriNav::ModuriTab::Borderless, "Borderless",   10 },
        { ModuriNav::ModuriTab::ModManager, "Mod Commands",  8 },
        { ModuriNav::ModuriTab::LowFps,     "LOW FPS?",      1 }
    };
    std::vector<ModRailEntry> availMods;
    for (const auto& m : allModEntries)
    {
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Minimap))
            availMods.push_back(m);
    }

    // =========================================================================
    // RESPONSIVE RESOLUTION-SCALED DESIGN (MODURI.RO DARK OLED SYSTEM)
    // Single-Page 3D Minimap layout with permanent Left Mods Sidebar
    // =========================================================================
    static int s_resizingEdge = 0;
    static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
    bool railCollapsed = ModuriNav::IsRailCollapsed();
    float colFactor = ModuriNav::GetColWidthFactor();
    const float padX = 14.0f * uiScale;
    const float splitGap = 14.0f * uiScale;
    const float colGap = 12.0f * uiScale;
    const float baseColW = 314.0f;
    float railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
    float colW = baseColW * colFactor * uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 42.0f * uiScale;
    const float gap = 9.0f * uiScale;
    const float titleH = 48.0f * uiScale;

    const int col1Rows = 9;
    const int col2Rows = 8;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Minimap, (std::max)(col1Rows, col2Rows));
    const float winH = titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    const bool wasPickerOpen = g_colorPickerOpen;
    const bool popupOpen = (g_activeDropdown.id != 0) || g_colorPickerOpen;
    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, popupOpen,
        padX, splitGap, colGap, baseColW, titleH, uiScale,
        g_winPosX, g_winPosY, winW, winH,
        railCollapsed, colFactor,
        s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
        resizeHover);
    if (s_resizingEdge != 0)
    {
        railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
        colW = baseColW * colFactor * uiScale;
        rightAreaOffX = padX + railW + splitGap * 2.0f;
        rightAreaW = colW * 2.0f + colGap;
        winW = rightAreaOffX + rightAreaW + padX;
        g_activeDropdown.id = 0;
        g_colorPickerOpen = false;
    }

    // Titlebar dragging EXCLUDES the right close button area
    const float closeAreaW = 42.0f * uiScale;
    const bool inTitleBar = (mouseX >= g_winPosX && mouseX <= g_winPosX + winW - closeAreaW &&
                             mouseY >= g_winPosY && mouseY <= g_winPosY + titleH);
    if (lmbClicked && inTitleBar && !popupOpen && s_resizingEdge == 0)
    {
        g_dragging = true;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased)
    {
        g_dragging = false;
    }
    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = std::clamp(g_winPosX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
    g_winPosY = std::clamp(g_winPosY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const int initialDropdownId = g_activeDropdown.id;
    const bool uiClicked = lmbClicked && !popupOpen && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !popupOpen && !g_dragging && (s_resizingEdge == 0);

    // Window container (#win: rounded box, shadow + bg + border)
    DrawRoundedRect(pDevice, winX + 4.0f * uiScale, winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, COL_SHADOW);
    DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * uiScale, COL_WIN_BG);
    DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);

    // Title bar
    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - 3D Minimap", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    // Close X button (occupies right header area)
    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    const float cxCross = winX + winW - closeAreaW * 0.5f;
    const float cyCross = winY + titleH * 0.5f;
    const DWORD crossCol = closeHover ? 0xFFFFFFFF : COL_MUTED;
    const float crossR = 5.5f * uiScale;
    const float crossThick = 1.6f * uiScale;
    MenuIcons::DrawThickLine(pDevice, cxCross - crossR, cyCross - crossR, cxCross + crossR, cyCross + crossR, crossThick, crossCol);
    MenuIcons::DrawThickLine(pDevice, cxCross + crossR, cyCross - crossR, cxCross - crossR, cyCross + crossR, crossThick, crossCol);
    if (closeHover && (uiClicked || lmbClicked))
    {
        Close();
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // SINGLE-PAGE VIEW — Left Permanent Mods Rail + 2-Column Minimap Settings
    // =========================================================================
    {
        MenuIcons::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
        const float sepX = winX + padX + railW + splitGap;
        MenuIcons::DrawFilledBox(pDevice, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

        const float secLabelY = winY + titleH + 8.0f * uiScale;
        const float rowsTopY = secLabelY + 22.0f * uiScale;
        const float rx = winX + padX;
        const float rightX = winX + rightAreaOffX;
        const float col1X = rightX;
        const float col2X = rightX + colW + colGap;

        bool railToggled = false;
        bool railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDevice, s_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, uiScale, railToggled, railBtnHovered);
        if (railToggled)
        {
            g_activeDropdown.id = 0;
            g_colorPickerOpen = false;
        }

        if (s_pSmallFont)
        {
            RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "RADAR & PROJECTION", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

            RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "SIZE, BORDER & POSITION", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }

        const char* hoveredRailTip = (!popupOpen && !g_dragging && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

        // 1. Left Permanent Mods Rail (with collapsible More settings)
        if (ModuriNav::DrawLeftRail(
                pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Minimap,
                rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
                mouseX, mouseY, uiDown && !popupOpen, uiClicked && !popupOpen, uiScale,
                DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
                hoveredRailTip, hoveredRailTipCy))
        {
            cleanupAndExit();
            return;
        }

        // 2. Column 1: Radar & Projection
        float c1y = rowsTopY;

        {
            bool modEnabled = RadarConfig::GetEnabled();
            if (DrawSnowyToggle(pDevice, s_pFont, "Minimap (3D)", modEnabled, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                RadarConfig::SetEnabled(!modEnabled);
                GpsRenderer::SetPathfindingPatchesEnabled(!modEnabled && RadarConfig::GetGps());
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        {
            bool radar3D = RadarConfig::GetRadar3D();
            if (DrawSnowyToggle(pDevice, s_pFont, "3D Perspective", radar3D, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                RadarConfig::SetRadar3D(!radar3D);
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        {
            RadarConfig::RadarShape curShape = RadarConfig::GetRadarShape();
            const char* shapeStr = "Circle";
            if (curShape == RadarConfig::RadarShape::Square)
                shapeStr = "Square";
            else if (curShape == RadarConfig::RadarShape::Rectangle)
                shapeStr = "Rectangle";
            else if (curShape == RadarConfig::RadarShape::GTA6)
                shapeStr = "GTA 6";
            char shapeLabel[64];
            sprintf_s(shapeLabel, "Type: %s", shapeStr);
            const bool isOpen = (g_activeDropdown.id == 1);
            if (DrawSnowyDropdown(pDevice, s_pFont, shapeLabel, col1X, c1y, colW, btnH, isOpen, mouseX, mouseY, uiDown, uiClicked, false, 0, -1, uiScale))
            {
                g_colorPickerOpen = false;
                g_draggingWheel = false;
                g_activeDropdown.id = 1;
                g_activeDropdown.x = col1X;
                g_activeDropdown.y = c1y + btnH + 4.0f * uiScale;
                g_activeDropdown.w = colW;
                g_activeDropdown.selectedIdx = static_cast<int>(curShape);
                g_activeDropdown.items = {
                    { "Circle",    static_cast<int>(RadarConfig::RadarShape::Circle) },
                    { "Square",    static_cast<int>(RadarConfig::RadarShape::Square) },
                    { "Rectangle", static_cast<int>(RadarConfig::RadarShape::Rectangle) },
                    { "GTA 6",     static_cast<int>(RadarConfig::RadarShape::GTA6) }
                };
            }
            c1y += btnH + gap;
        }

        {
            RadarConfig::MapStyle curMap = RadarConfig::GetMapStyle();
            const char* mapStr = "Definitive";
            if (curMap == RadarConfig::MapStyle::Improved)
                mapStr = "Purple (HD)";
            else if (curMap == RadarConfig::MapStyle::GTA6Day)
                mapStr = "GTA 6 (Day)";
            else if (curMap == RadarConfig::MapStyle::GTA6Night)
                mapStr = "GTA 6 (Night)";
            else if (curMap == RadarConfig::MapStyle::GTA6Auto)
                mapStr = "GTA 6 (Auto Day/Night)";
            else if (curMap == RadarConfig::MapStyle::Classic)
                mapStr = "Classic (SA)";
            else if (curMap == RadarConfig::MapStyle::Winter)
                mapStr = "Winter";
            char mapLabel[64];
            sprintf_s(mapLabel, "Map: %s", mapStr);
            const bool isOpen = (g_activeDropdown.id == 2);
            if (DrawSnowyDropdown(pDevice, s_pFont, mapLabel, col1X, c1y, colW, btnH, isOpen, mouseX, mouseY, uiDown, uiClicked, false, 0, -1, uiScale))
            {
                g_colorPickerOpen = false;
                g_draggingWheel = false;
                g_activeDropdown.id = 2;
                g_activeDropdown.x = col1X;
                g_activeDropdown.y = c1y + btnH + 4.0f * uiScale;
                g_activeDropdown.w = colW;
                g_activeDropdown.items = {
                    { "Definitive",             static_cast<int>(RadarConfig::MapStyle::Definitive) },
                    { "GTA 6 (Day)",            static_cast<int>(RadarConfig::MapStyle::GTA6Day) },
                    { "GTA 6 (Night)",          static_cast<int>(RadarConfig::MapStyle::GTA6Night) },
                    { "GTA 6 (Auto Day/Night)", static_cast<int>(RadarConfig::MapStyle::GTA6Auto) },
                    { "Classic (SA)",           static_cast<int>(RadarConfig::MapStyle::Classic) },
                    { "Purple (HD)",            static_cast<int>(RadarConfig::MapStyle::Improved) },
                    { "Winter",                 static_cast<int>(RadarConfig::MapStyle::Winter) }
                };
                g_activeDropdown.selectedIdx = 0;
                for (size_t idx = 0; idx < g_activeDropdown.items.size(); ++idx)
                {
                    if (g_activeDropdown.items[idx].valueTag == static_cast<int>(curMap))
                    {
                        g_activeDropdown.selectedIdx = static_cast<int>(idx);
                        break;
                    }
                }
            }
            c1y += btnH + gap;
        }

        {
            bool gps = RadarConfig::GetGps();
            if (DrawSnowyToggle(pDevice, s_pFont, "GPS Route", gps, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                RadarConfig::SetGps(!gps);
                GpsRenderer::SetPathfindingPatchesEnabled(!gps);
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        {
            char zoomLabel[64];
            sprintf_s(zoomLabel, "Quick Zoom : Key [%s]", RadarConfig::GetZoomKeyStr().c_str());
            if (DrawSnowyButton(pDevice, s_pFont, zoomLabel, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                ShowToast("Press 'G' in-game to zoom");
            }
            c1y += btnH + gap;
        }

        {
            float curDist = static_cast<float>(RadarConfig::GetMapDistancePercent());
            if (DrawSnowySlider(pDevice, s_pFont, "Map Distance", col1X, c1y, colW, btnH, 70.0f, 160.0f, curDist, "%.0f%%", mouseX, mouseY, uiDown, uiClicked, 8, uiScale))
                RadarConfig::SetMapDistancePercent(static_cast<int>(curDist + 0.5f));
            c1y += btnH + gap;
        }

        {
            const bool showTip = ModuriWelcome::IsTipEnabled(RadarConfig::GetIniPath().c_str());
            if (DrawSnowyToggle(pDevice, s_pFont, "Startup Chat Tip", showTip, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
            {
                ModuriWelcome::SetTipEnabled(!showTip, RadarConfig::GetIniPath().c_str());
                ShowToast("Saved");
            }
        }

        // 3. Column 2: Size, Border & Position (8 rows)
        float c2y = rowsTopY;

        float curSize = static_cast<float>(RadarConfig::GetCircleSize());
        if (DrawSnowySlider(pDevice, s_pFont, "Radar Size", col2X, c2y, colW, btnH, 180.0f, 450.0f, curSize, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 1, uiScale))
            RadarConfig::SetCircleSize(static_cast<int>(curSize + 0.5f));
        c2y += btnH + gap;

        float curBorder = static_cast<float>(RadarConfig::GetBorderThickness());
        if (DrawSnowySlider(pDevice, s_pFont, "Border Width", col2X, c2y, colW, btnH, 0.0f, 8.0f, curBorder, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 2, uiScale))
            RadarConfig::SetBorderThickness(static_cast<int>(curBorder + 0.5f));
        c2y += btnH + gap;

        {
            int curBorderR = 255, curBorderG = 255, curBorderB = 255, curBorderA = 255;
            RadarConfig::GetBorderColor(curBorderR, curBorderG, curBorderB, curBorderA);
            char colName[32];
            FormatColorName(curBorderR, curBorderG, curBorderB, false, colName, sizeof(colName));
            char borderBtnText[64];
            sprintf_s(borderBtnText, "Border Color: %s", colName);
            DWORD curBorderColorDword = D3DCOLOR_ARGB(255, curBorderR, curBorderG, curBorderB);

            const bool isPickerOpen = g_colorPickerOpen;
            if (DrawSnowyDropdown(pDevice, s_pFont, borderBtnText, col2X, c2y, colW, btnH, isPickerOpen, mouseX, mouseY, uiDown, uiClicked, true, curBorderColorDword, -1, uiScale))
            {
                g_colorPickerOpen = !g_colorPickerOpen;
                g_colorPickerX = col2X;
                g_colorPickerY = c2y;
                g_draggingWheel = false;
                g_activeDropdown.id = 0;
            }
            c2y += btnH + gap;
        }

        float curBorderOpacity = static_cast<float>(RadarConfig::GetBorderOpacityPercent());
        if (DrawSnowySlider(pDevice, s_pFont, "Border Alpha", col2X, c2y, colW, btnH, 0.0f, 100.0f, curBorderOpacity, "%.0f%%", mouseX, mouseY, uiDown, uiClicked, 6, uiScale))
            RadarConfig::SetBorderOpacityPercent(static_cast<int>(curBorderOpacity + 0.5f));
        c2y += btnH + gap;

        float curMapOpacity = static_cast<float>(RadarConfig::GetMapOpacityPercent());
        if (DrawSnowySlider(pDevice, s_pFont, "Map Opacity", col2X, c2y, colW, btnH, 30.0f, 100.0f, curMapOpacity, "%.0f%%", mouseX, mouseY, uiDown, uiClicked, 7, uiScale))
            RadarConfig::SetMapOpacityPercent(static_cast<int>(curMapOpacity + 0.5f));
        c2y += btnH + gap;

        float curBlipScale = static_cast<float>(RadarConfig::GetBlipIconScalePercent());
        if (DrawSnowySlider(pDevice, s_pFont, "Blip Scale", col2X, c2y, colW, btnH, 50.0f, 250.0f, curBlipScale, "%.0f%%", mouseX, mouseY, uiDown, uiClicked, 3, uiScale))
            RadarConfig::SetBlipIconScalePercent(static_cast<int>(curBlipScale + 0.5f));
        c2y += btnH + gap;

        float curOffX = static_cast<float>(RadarConfig::GetOffsetX());
        if (DrawSnowySlider(pDevice, s_pFont, "Offset X", col2X, c2y, colW, btnH, 0.0f, 400.0f, curOffX, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 4, uiScale))
            RadarConfig::SetOffsetX(static_cast<int>(curOffX + 0.5f));
        c2y += btnH + gap;

        float curOffY = static_cast<float>(RadarConfig::GetOffsetY());
        if (DrawSnowySlider(pDevice, s_pFont, "Offset Y", col2X, c2y, colW, btnH, 0.0f, 300.0f, curOffY, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 5, uiScale))
            RadarConfig::SetOffsetY(static_cast<int>(curOffY + 0.5f));

        // 4. Bottom Action Row + Footer
        const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
        if (DrawSnowyButton(pDevice, s_pFont, "Reset to Defaults", col1X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            RadarConfig::ResetToDefaults();
            g_activeDropdown.id = 0;
            g_colorPickerOpen = false;
            ShowToast("Reset to Defaults");
        }

        if (DrawSnowyButton(pDevice, s_pFont, "Close", col2X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }

        const float footY = winY + winH - 28.0f * uiScale;
        RECT rcFooter = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | Press 'G' to quick zoom | /modminimap  /mods", -1, &rcFooter, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);
    }

    // =========================================================================
    // POPUP: MOD SELECTOR DROPDOWN LIST
    // =========================================================================
    if (g_activeDropdown.id != 0 && !g_activeDropdown.items.empty())
    {
        const float itemH = 40.0f * uiScale;
        const float popupH = static_cast<float>(g_activeDropdown.items.size()) * itemH + 4.0f * uiScale;
        float popupY = g_activeDropdown.y;
        if (popupY + popupH > screenH - 10.0f)
            popupY = g_activeDropdown.y - btnH - 4.0f * uiScale - popupH;

        DrawRoundedRect(pDevice, g_activeDropdown.x + 2.0f * uiScale, popupY + 3.0f * uiScale, g_activeDropdown.w, popupH, 3.0f * uiScale, COL_SHADOW);
        DrawRoundedRect(pDevice, g_activeDropdown.x, popupY, g_activeDropdown.w, popupH, 3.0f * uiScale, COL_BTN);
        DrawRoundedBorder(pDevice, g_activeDropdown.x, popupY, g_activeDropdown.w, popupH, 3.0f * uiScale, 1.0f * uiScale, COL_ACCENT);

        bool clickedItem = false;
        int chosenIdx = -1;
        DropdownItem chosenItem;

        for (size_t k = 0; k < g_activeDropdown.items.size(); ++k)
        {
            const float iy = popupY + 2.0f * uiScale + static_cast<float>(k) * itemH;
            const bool itemHov = (mouseX >= g_activeDropdown.x + 2.0f * uiScale && mouseX <= g_activeDropdown.x + g_activeDropdown.w - 2.0f * uiScale &&
                                  mouseY >= iy && mouseY <= iy + itemH);
            const bool isSelected = (static_cast<int>(k) == g_activeDropdown.selectedIdx);

            const float rowX = g_activeDropdown.x + 4.0f * uiScale;
            const float rowW = g_activeDropdown.w - 8.0f * uiScale;
            const float rowY = iy + 1.5f * uiScale;
            const float rowH = itemH - 3.0f * uiScale;

            if (isSelected)
            {
                DrawRoundedRect(pDevice, rowX, rowY, rowW, rowH, 3.0f * uiScale, itemHov ? COL_DD_SEL_H : COL_DD_SEL);
                DrawRoundedRect(pDevice, rowX + 3.0f * uiScale, iy + 7.0f * uiScale, 3.0f * uiScale, itemH - 14.0f * uiScale, 1.5f * uiScale, COL_ACCENT);
            }
            else if (itemHov)
            {
                DrawRoundedRect(pDevice, rowX, rowY, rowW, rowH, 3.0f * uiScale, COL_BTN_H);
            }

            const auto& di = g_activeDropdown.items[k];
            float itemTxtX = g_activeDropdown.x + 16.0f * uiScale;
            if (di.hasSwatch)
            {
                const float swSz = 14.0f * uiScale;
                DrawRoundedRect(pDevice, g_activeDropdown.x + 15.0f * uiScale, iy + (itemH - swSz) * 0.5f, swSz, swSz, 2.0f * uiScale, (di.swatchColor & 0x00FFFFFF) | 0xFF000000);
                itemTxtX = g_activeDropdown.x + 36.0f * uiScale;
            }
            else if (di.modIconType >= 0)
            {
                DrawModIconByType(pDevice, di.modIconType, g_activeDropdown.x + 25.0f * uiScale, iy + itemH * 0.5f, isSelected ? COL_ACCENT : COL_MUTED);
                itemTxtX = g_activeDropdown.x + 44.0f * uiScale;
            }

            RECT rcItem = {
                static_cast<LONG>(itemTxtX),
                static_cast<LONG>(iy),
                static_cast<LONG>(g_activeDropdown.x + g_activeDropdown.w - 34.0f * uiScale),
                static_cast<LONG>(iy + itemH)
            };
            if (s_pFont)
                s_pFont->DrawTextA(nullptr, di.label.c_str(), -1, &rcItem, DT_LEFT | DT_VCENTER | DT_SINGLELINE, (isSelected || itemHov) ? COL_TEXT : COL_DD_UNSEL);
            if (isSelected)
                MenuIcons::DrawIconCheck(pDevice, g_activeDropdown.x + g_activeDropdown.w - 20.0f * uiScale, iy + itemH * 0.5f, COL_ACCENT, uiScale);

            if (itemHov && lmbClicked)
            {
                chosenIdx = static_cast<int>(k);
                chosenItem = di;
                clickedItem = true;
            }
        }

        if (clickedItem)
        {
            const int closingId = g_activeDropdown.id;
            g_activeDropdown.id = 0;
            ApplyDropdownChoice(closingId, chosenIdx, chosenItem);
            if (!s_isOpen)
            {
                cleanupAndExit();
                return;
            }
        }
        else if (lmbClicked && (g_activeDropdown.id == initialDropdownId))
        {
            const bool insidePopup = (mouseX >= g_activeDropdown.x && mouseX <= g_activeDropdown.x + g_activeDropdown.w &&
                                      mouseY >= popupY && mouseY <= popupY + popupH);
            if (!insidePopup)
            {
                g_activeDropdown.id = 0;
            }
        }
    }

    // =========================================================================
    // POPUP: CIRCULAR HSV COLOR WHEEL + 8 PRESET DOTS
    // =========================================================================
    if (g_colorPickerOpen)
    {
        const bool colorPickerJustOpened = !wasPickerOpen;
        const bool popClicked = lmbClicked && !colorPickerJustOpened;

        const float popW = 240.0f * uiScale;
        const float popH = 250.0f * uiScale;
        float popX = winX + winW + 8.0f * uiScale;
        if (popX + popW > screenW - 8.0f)
            popX = winX - popW - 8.0f * uiScale;
        if (popX < 8.0f)
            popX = winX + (winW - popW) * 0.5f;

        float popY = g_colorPickerY;
        if (popY + popH > screenH - 8.0f)
            popY = screenH - popH - 8.0f;
        if (popY < 8.0f)
            popY = 8.0f;

        int curR = 255, curG = 255, curB = 255, curA = 255;
        RadarConfig::GetBorderColor(curR, curG, curB, curA);
        DWORD curColDword = D3DCOLOR_ARGB(255, curR, curG, curB);

        DrawRoundedRect(pDevice, popX + 4.0f * uiScale, popY + 5.0f * uiScale, popW, popH, 5.0f * uiScale, COL_SHADOW);
        DrawRoundedRect(pDevice, popX, popY, popW, popH, 5.0f * uiScale, COL_WIN_BG);
        DrawRoundedBorder(pDevice, popX, popY, popW, popH, 5.0f * uiScale, 1.0f * uiScale, COL_ACCENT);

        // Header Title
        RECT rcPopTitle = { static_cast<LONG>(popX + 12.0f * uiScale), static_cast<LONG>(popY + 9.0f * uiScale), static_cast<LONG>(popX + 170.0f * uiScale), static_cast<LONG>(popY + 28.0f * uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "BORDER COLOR", -1, &rcPopTitle, DT_LEFT | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        // Current color swatch in header
        const float headSwW = 28.0f * uiScale;
        const float headSwH = 15.0f * uiScale;
        MenuIcons::DrawFilledBox(pDevice, popX + popW - headSwW - 12.0f * uiScale, popY + 9.0f * uiScale, headSwW, headSwH, curColDword);
        MenuIcons::DrawRectOutline(pDevice, popX + popW - headSwW - 12.0f * uiScale, popY + 9.0f * uiScale, headSwW, headSwH, 1.0f * uiScale, D3DCOLOR_ARGB(160, 255, 255, 255));

        const float wheelCx = popX + popW * 0.5f;
        const float wheelCy = popY + 94.0f * uiScale;
        const float wheelR  = 60.0f * uiScale;

        DrawColorWheelFan(pDevice, wheelCx, wheelCy, wheelR);
        DrawCircleOutline(pDevice, wheelCx, wheelCy, wheelR, COL_BORDER);

        const float cdx = mouseX - wheelCx;
        const float cdy = mouseY - wheelCy;
        const float cdist = sqrtf(cdx * cdx + cdy * cdy);

        if (popClicked && cdist <= wheelR + 2.0f * uiScale)
            g_draggingWheel = true;
        if (lmbReleased)
        {
            if (g_draggingWheel)
            {
                RadarConfig::Save();
                ShowToast("Saved");
            }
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
            RadarConfig::SetBorderColor(nr, ng, nb, curA);
        }

        // Crosshair ring at current HSV coordinates
        {
            float curHue = 0.0f, curSat = 0.0f;
            RgbToHueSat(curR, curG, curB, curHue, curSat);
            const float curAng = curHue * 2.0f * 3.14159265f;
            const float ringX = wheelCx + cosf(curAng) * (curSat * wheelR);
            const float ringY = wheelCy + sinf(curAng) * (curSat * wheelR);
            DrawCircleOutline(pDevice, ringX, ringY, 5.5f * uiScale, D3DCOLOR_ARGB(255, 0, 0, 0));
            DrawCircleOutline(pDevice, ringX, ringY, 4.5f * uiScale, D3DCOLOR_ARGB(255, 255, 255, 255));
        }

        // 8 Preset Color Dots below wheel
        const float dotRowY = popY + 168.0f * uiScale;
        RECT rcDotTitle = { static_cast<LONG>(popX + 12.0f * uiScale), static_cast<LONG>(dotRowY), static_cast<LONG>(popX + 180.0f * uiScale), static_cast<LONG>(dotRowY + 16.0f * uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "PRESETS", -1, &rcDotTitle, DT_LEFT | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        const float dotSize = 20.0f * uiScale;
        const float dotSpacing = 5.0f * uiScale;
        const float dotsTotalW = static_cast<float>(kBorderPresetCount) * dotSize + static_cast<float>(kBorderPresetCount - 1) * dotSpacing;
        const float dotsStartX = popX + (popW - dotsTotalW) * 0.5f;
        const float dotsY = dotRowY + 20.0f * uiScale;

        for (int i = 0; i < kBorderPresetCount; ++i)
        {
            const float dotX = dotsStartX + static_cast<float>(i) * (dotSize + dotSpacing);
            const bool dotHover = (mouseX >= dotX && mouseX <= dotX + dotSize &&
                                   mouseY >= dotsY && mouseY <= dotsY + dotSize);
            const DWORD dotCol = D3DCOLOR_ARGB(255, kBorderPresets[i].r, kBorderPresets[i].g, kBorderPresets[i].b);

            MenuIcons::DrawFilledBox(pDevice, dotX, dotsY, dotSize, dotSize, dotCol);
            MenuIcons::DrawRectOutline(pDevice, dotX, dotsY, dotSize, dotSize, 1.0f * uiScale, dotHover ? COL_ACCENT : D3DCOLOR_ARGB(200, 0, 0, 0));

            if (dotHover && popClicked)
            {
                RadarConfig::SetBorderColor(kBorderPresets[i].r, kBorderPresets[i].g, kBorderPresets[i].b, curA);
                RadarConfig::Save();
                ShowToast("Saved");
            }
        }

        // Close on outside click
        const bool insidePopup = (mouseX >= popX && mouseX <= popX + popW && mouseY >= popY && mouseY <= popY + popH);
        const bool insideBtn   = (mouseX >= g_colorPickerX && mouseX <= g_colorPickerX + colW && mouseY >= g_colorPickerY && mouseY <= g_colorPickerY + btnH);
        if (popClicked && !insidePopup && !insideBtn)
        {
            g_colorPickerOpen = false;
            g_draggingWheel = false;
        }
    }

    // =========================================================================
    // TOAST NOTIFICATION BANNER (#toast: bottom 60px, centered, auto-sized)
    // =========================================================================
    const DWORD nowTick = GetTickCount();
    if (!g_toastText.empty() && (nowTick - g_toastTick < 1000))
    {
        RECT rcCalc = { 0, 0, 0, 0 };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float minW  = 120.0f * uiScale;
        const float toastW = (std::max)(minW, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * uiScale;
        DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_H);
        DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_ACCENT);
        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    // Draw vector cursor
    DrawCursor(pDevice, mouseX, mouseY, uiScale);

    cleanupAndExit();
}
