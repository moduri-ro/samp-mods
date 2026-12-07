#include "SettingsMenu.h"
#include "Config.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "MenuIcons.h"

#include "game_sa/CPad.h"
#include "game_sa/CGame.h"
#include "RenderWare.h"
#include "plugin.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include <shellapi.h>

bool SettingsMenu::s_isOpen = false;
int SettingsMenu::s_activeCategory = 0; // 0 = Main Page, 1 = Style & Gauge, 2 = Vehicle Telemetry, 3 = Position & Size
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

    // MODURI.RO Dark OLED Color Tokens:
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(252, 14, 15, 22);     // #0B0B12 / #0E0F16 Window Bg
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);        // #050509 (--btn)
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);     // #15151F (--btn-h)
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 29, 29, 44);     // #1D1D2C (:active)
    constexpr DWORD COL_DD_SEL    = D3DCOLOR_ARGB(255, 21, 21, 30);     // #15151E Selected / Active card fill
    constexpr DWORD COL_DD_SEL_H  = D3DCOLOR_ARGB(255, 29, 29, 42);     // #1D1D2A Selected / Active card hover
    constexpr DWORD COL_DD_SEL_B  = D3DCOLOR_ARGB(255, 46, 48, 68);     // #2E3044 Clean neutral active border
    constexpr DWORD COL_DD_UNSEL  = D3DCOLOR_ARGB(255, 168, 174, 196);  // #A8AEC4 Unselected item text
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);     // #23232F (--border)
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240);  // #E8E8F0 (--text)
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176);  // #9A9AB0 (--muted)
    constexpr DWORD COL_THUMB     = D3DCOLOR_ARGB(255, 59, 59, 94);     // #3B3B5E (--thumb)
    constexpr DWORD COL_THUMB_H   = D3DCOLOR_ARGB(255, 74, 74, 120);    // #4A4A78 (--thumb-h)
    constexpr DWORD COL_ACCENT    = D3DCOLOR_ARGB(255, 139, 92, 246);   // #8B5CF6 (--accent)
    constexpr DWORD COL_PV_BG     = D3DCOLOR_ARGB(255, 16, 18, 26);     // #10121A (#pv)
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(130, 0, 0, 0);        // Drop shadow
    constexpr DWORD COL_GREEN     = D3DCOLOR_ARGB(255, 52, 211, 153);   // #34D399
    constexpr DWORD COL_RED       = D3DCOLOR_ARGB(255, 248, 113, 113);  // #F87171

    DWORD g_lastActionTick = 0;
    bool g_fontRegistered = false;

    float g_uiScale = 1.0f;
    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;
    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;

    std::string g_toastText = "";
    DWORD g_toastTick = 0;

    void ShowToast(const char* msg = "Saved")
    {
        g_toastText = msg ? msg : "Saved";
        g_toastTick = GetTickCount();
    }

    struct DropdownItem
    {
        std::string label;
        int modIconType = -1;
        int valueTag = 0;
    };

    struct ActiveDropdownInfo
    {
        int id = 0;
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        int selectedIdx = 0;
        std::vector<DropdownItem> items;
    };
    ActiveDropdownInfo g_activeDropdown;

    void ApplyDropdownChoice(int dropdownId, int selectedIdx, const DropdownItem& item)
    {
        switch (dropdownId)
        {
        case 1: // Speedo Style
            Config::SetStyle(selectedIdx);
            ShowToast("Saved");
            break;
        case 3: // Position Preset
            if (selectedIdx == 0) { Config::SetOffsetX(20.0f); Config::SetOffsetY(20.0f); }
            else if (selectedIdx == 1) { Config::SetOffsetX(40.0f); Config::SetOffsetY(40.0f); }
            else if (selectedIdx == 2) { Config::SetOffsetX(120.0f); Config::SetOffsetY(20.0f); }
            ShowToast("Saved");
            break;
        default:
            break;
        }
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
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(totalPts * 2), verts.data(), sizeof(MenuVertex2D));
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

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text, float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, borCol);

        if (pFont && text)
        {
            if (text[0] == '<' && text[1] == '-' && text[2] == ' ')
            {
                const char* cleanText = text + 3;
                RECT rcCalc = { 0, 0, 0, 0 };
                pFont->DrawTextA(nullptr, cleanText, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
                const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
                const float arrowW = 14.0f * g_uiScale;
                const float arrowGap = 9.0f * g_uiScale;
                const float startX = x + (w - (arrowW + arrowGap + textW)) * 0.5f;
                const float arrowCy = y + h * 0.5f;

                MenuIcons::DrawThickLine(pDevice, startX + 0.5f * g_uiScale, arrowCy, startX + arrowW, arrowCy, 1.6f * g_uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy + 0.3f * g_uiScale, startX + 5.5f * g_uiScale, arrowCy - 5.0f * g_uiScale, 1.6f * g_uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy - 0.3f * g_uiScale, startX + 5.5f * g_uiScale, arrowCy + 5.0f * g_uiScale, 1.6f * g_uiScale, COL_TEXT);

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

    bool DrawSnowyToggle(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label, bool state, float x, float y, float w, float h, float mouseX, float mouseY, bool lmbDown, bool uiClicked)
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
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, borCol);

        if (state)
        {
            DrawRoundedRect(pDevice, x + 4.0f * g_uiScale, y + 9.0f * g_uiScale, 3.0f * g_uiScale, h - 18.0f * g_uiScale, 1.5f * g_uiScale, COL_ACCENT);
            MenuIcons::DrawIconCheck(pDevice, x + w - 20.0f * g_uiScale, y + h * 0.5f, COL_ACCENT, g_uiScale);
        }

        RECT rc = { static_cast<LONG>(x + 26.0f * g_uiScale), static_cast<LONG>(y), static_cast<LONG>(x + w - 26.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont)
            pFont->DrawTextA(nullptr, fullText, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, state ? COL_TEXT : COL_MUTED);
        return (hovered && uiClicked);
    }

    bool DrawSnowyDropdown(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* curText, float x, float y, float w, float h, bool isOpen, float mouseX, float mouseY, bool lmbDown, bool uiClicked, int modIconType = -1)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : ((hovered || isOpen) ? COL_BTN_H : COL_BTN);
        const DWORD borCol = isOpen ? COL_ACCENT : (hovered ? D3DCOLOR_ARGB(255, 56, 58, 82) : COL_BORDER);
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, borCol);

        float textLeft = x + 14.0f * g_uiScale;
        if (modIconType >= 0)
        {
            DrawModIconByType(pDevice, modIconType, x + 24.0f * g_uiScale, y + h * 0.5f, COL_ACCENT);
            textLeft = x + 44.0f * g_uiScale;
        }

        RECT rc = { static_cast<LONG>(textLeft), static_cast<LONG>(y), static_cast<LONG>(x + w - 30.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont && curText)
            pFont->DrawTextA(nullptr, curText, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float triCx = x + w - 16.0f * g_uiScale;
        const float triCy = y + h * 0.5f;
        const float ts = 5.0f * g_uiScale;
        MenuVertex2D tri[3];
        if (isOpen)
        {
            tri[0] = { triCx,      triCy - ts * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + ts, triCy + ts * 0.8f, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx - ts, triCy + ts * 0.8f, 0.0f, 1.0f, COL_TEXT };
        }
        else
        {
            tri[0] = { triCx - ts, triCy - ts * 0.7f, 0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + ts, triCy - ts * 0.7f, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx,      triCy + ts * 0.9f, 0.0f, 1.0f, COL_TEXT };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(MenuVertex2D));
        return (hovered && uiClicked);
    }

    bool DrawSnowySlider(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* name, float x, float y, float w, float h, float minVal, float maxVal, float& val, const char* formatStr, float mouseX, float mouseY, bool lmbDown, bool lmbClicked, int sliderId)
    {
        float labelW = 108.0f * g_uiScale;
        if (pFont && name)
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, name, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            labelW = (std::max)(labelW, textW + 8.0f * g_uiScale);
        }
        labelW = (std::min)(labelW, w * 0.46f);

        RECT rcName = { static_cast<LONG>(x + 4.0f * g_uiScale), static_cast<LONG>(y), static_cast<LONG>(x + labelW - 4.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont && name)
            pFont->DrawTextA(nullptr, name, -1, &rcName, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float trackX = x + labelW;
        const float trackW = w - labelW;
        const float trackH = h;
        const float trackY = y;
        const float thumbW = 38.0f * g_uiScale;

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
                Config::Save();
                ShowToast("Saved");
            }
        }

        const bool isActive = (s_activeSlider == sliderId);
        const DWORD trackBor = (hovered || isActive) ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, trackX, trackY, trackW, trackH, rad, COL_BTN);
        DrawRoundedBorder(pDevice, trackX, trackY, trackW, trackH, rad, 1.0f * g_uiScale, trackBor);

        const float t = std::clamp((val - minVal) / (maxVal - minVal), 0.0f, 1.0f);
        const float thumbX = trackX + 1.0f + t * (trackW - thumbW - 2.0f);
        const float thumbY = trackY + 1.0f;
        const float thumbH = trackH - 2.0f;
        DrawRoundedRect(pDevice, thumbX, thumbY, thumbW, thumbH, 2.0f * g_uiScale, (hovered || isActive) ? COL_THUMB_H : COL_THUMB);

        char valBuf[32];
        sprintf_s(valBuf, formatStr, val);
        RECT rcVal = { static_cast<LONG>(trackX), static_cast<LONG>(trackY), static_cast<LONG>(trackX + trackW), static_cast<LONG>(trackY + trackH) };
        if (pFont)
            pFont->DrawTextA(nullptr, valBuf, -1, &rcVal, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        return changed;
    }

    // Live Speedometer Preview Box (#pvwrap + #pv: shared on single page)
    void DrawSpeedoPreviewBox(IDirect3DDevice9* pDevice, ID3DXFont* pTitleFont, ID3DXFont* pFont, ID3DXFont* pSmallFont, float x, float y, float w)
    {
        const float s = g_uiScale;
        RECT rcCap = { static_cast<LONG>(x + 2.0f * s), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + 18.0f * s) };
        if (pSmallFont)
            pSmallFont->DrawTextA(nullptr, "PREVIEW", -1, &rcCap, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        const float pvY = y + 22.0f * s;
        const float pvH = 118.0f * s;
        DrawRoundedRect(pDevice, x, pvY, w, pvH, 3.0f * s, COL_PV_BG);
        DrawRoundedBorder(pDevice, x, pvY, w, pvH, 3.0f * s, 1.0f * s, COL_BORDER);

        if (!Config::IsEnabled())
        {
            RECT rcOff = { static_cast<LONG>(x), static_cast<LONG>(pvY), static_cast<LONG>(x + w), static_cast<LONG>(pvY + pvH) };
            if (pFont)
                pFont->DrawTextA(nullptr, "Speedometer Disabled", -1, &rcOff, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_RED);
            return;
        }

        const int style = std::clamp(Config::GetStyle(), 0, 7);
        const char* unitStr = "KM/H";
        const char* spdValStr = "132";
        const float cx = x + w * 0.5f;
        const float cy = pvY + pvH * 0.5f;

        if (style == 5) // Minimal Arc (Default)
        {
            const float R = 38.0f * s;
            const float dialCy = cy + 6.0f * s;
            const float kPi = 3.14159265f;
            const float startA = 169.0f * (kPi / 180.0f);
            const float endA   = 315.0f * (kPi / 180.0f);
            const int segs = 18;
            for (int i = 0; i <= segs; ++i)
            {
                float p = static_cast<float>(i) / segs;
                float a = startA + (endA - startA) * p;
                float r1 = (i % 3 == 0) ? (R - 5.0f * s) : (R - 3.0f * s);
                float r2 = R + 2.0f * s;
                DWORD tc = (p <= 0.6f) ? ((p < 0.3f) ? D3DCOLOR_ARGB(255, 34, 211, 238) : D3DCOLOR_ARGB(255, 167, 139, 250))
                                       : D3DCOLOR_ARGB(55, 255, 255, 255);
                MenuIcons::DrawThickLine(pDevice, cx + cosf(a) * r1, dialCy + sinf(a) * r1, cx + cosf(a) * r2, dialCy + sinf(a) * r2, 2.0f * s, tc);
            }
            RECT rcSpd = { static_cast<LONG>(cx - 40.0f * s), static_cast<LONG>(dialCy - 16.0f * s), static_cast<LONG>(cx + 40.0f * s), static_cast<LONG>(dialCy + 6.0f * s) };
            if (pTitleFont)
                pTitleFont->DrawTextA(nullptr, spdValStr, -1, &rcSpd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            RECT rcU = { static_cast<LONG>(cx - 40.0f * s), static_cast<LONG>(dialCy + 5.0f * s), static_cast<LONG>(cx + 40.0f * s), static_cast<LONG>(dialCy + 20.0f * s) };
            if (pSmallFont)
                pSmallFont->DrawTextA(nullptr, unitStr, -1, &rcU, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            DrawRoundedRect(pDevice, cx - 28.0f * s, dialCy + 22.0f * s, 56.0f * s, 11.0f * s, 5.0f * s, D3DCOLOR_ARGB(140, 6, 8, 12));
            if (Config::ShowHealth())
            {
                const float hpBarX = cx + (Config::ShowFuel() && Config::ShowFuelBar() ? 46.0f : 48.0f) * s;
                DrawRoundedRect(pDevice, hpBarX, dialCy - 14.0f * s, 3.5f * s, 36.0f * s, 1.5f * s, D3DCOLOR_ARGB(40, 255, 255, 255));
                DrawRoundedRect(pDevice, hpBarX, dialCy - 8.0f * s, 3.5f * s, 30.0f * s, 1.5f * s, D3DCOLOR_ARGB(255, 74, 222, 128));
            }
            if (Config::ShowFuel() && Config::ShowFuelBar())
            {
                const float gasBarX = cx + (Config::ShowHealth() ? 58.0f : 48.0f) * s;
                DrawRoundedRect(pDevice, gasBarX, dialCy - 14.0f * s, 3.5f * s, 36.0f * s, 1.5f * s, D3DCOLOR_ARGB(40, 255, 255, 255));
                DrawRoundedRect(pDevice, gasBarX, dialCy - 4.0f * s, 3.5f * s, 26.0f * s, 1.5f * s, D3DCOLOR_ARGB(255, 251, 191, 36));
            }
        }
        else if (style == 4) // Lime Arc
        {
            const float R = 38.0f * s;
            const float dialCy = cy + 6.0f * s;
            const float kPi = 3.14159265f;
            const float startA = 150.0f * (kPi / 180.0f);
            const float endA   = 390.0f * (kPi / 180.0f);
            const float fillA  = startA + (endA - startA) * 0.55f;
            const int segs = 20;
            constexpr DWORD PV_LIME     = D3DCOLOR_ARGB(255, 182, 255, 46);
            constexpr DWORD PV_LIME_DIM = D3DCOLOR_ARGB(140, 74, 107, 18);

            float px = cx + cosf(startA) * R;
            float py = dialCy + sinf(startA) * R;
            for (int i = 1; i <= segs; ++i)
            {
                float a = startA + (endA - startA) * (static_cast<float>(i) / segs);
                float nx = cx + cosf(a) * R;
                float ny = dialCy + sinf(a) * R;
                MenuIcons::DrawThickLine(pDevice, px, py, nx, ny, 4.5f * s, PV_LIME_DIM);
                px = nx; py = ny;
            }
            px = cx + cosf(startA) * R;
            py = dialCy + sinf(startA) * R;
            for (int i = 1; i <= 12; ++i)
            {
                float a = startA + (fillA - startA) * (static_cast<float>(i) / 12.0f);
                float nx = cx + cosf(a) * R;
                float ny = dialCy + sinf(a) * R;
                MenuIcons::DrawThickLine(pDevice, px, py, nx, ny, 4.5f * s, PV_LIME);
                px = nx; py = ny;
            }
            RECT rcSpd = { static_cast<LONG>(cx - 40.0f * s), static_cast<LONG>(dialCy - 16.0f * s), static_cast<LONG>(cx + 40.0f * s), static_cast<LONG>(dialCy + 6.0f * s) };
            if (pTitleFont)
                pTitleFont->DrawTextA(nullptr, spdValStr, -1, &rcSpd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            RECT rcU = { static_cast<LONG>(cx - 40.0f * s), static_cast<LONG>(dialCy + 5.0f * s), static_cast<LONG>(cx + 40.0f * s), static_cast<LONG>(dialCy + 21.0f * s) };
            if (pSmallFont)
                pSmallFont->DrawTextA(nullptr, unitStr, -1, &rcU, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, PV_LIME);
            if (Config::ShowFuel())
            {
                MenuIcons::DrawFilledBox(pDevice, cx - 34.0f * s, dialCy + 28.0f * s, 18.0f * s, 3.0f * s, D3DCOLOR_ARGB(160, 0, 0, 0));
                MenuIcons::DrawFilledBox(pDevice, cx - 34.0f * s, dialCy + 28.0f * s, 13.0f * s, 3.0f * s, PV_LIME);
            }
            if (Config::ShowHealth())
            {
                MenuIcons::DrawFilledBox(pDevice, cx + 16.0f * s, dialCy + 28.0f * s, 18.0f * s, 3.0f * s, D3DCOLOR_ARGB(160, 0, 0, 0));
                MenuIcons::DrawFilledBox(pDevice, cx + 16.0f * s, dialCy + 28.0f * s, 15.0f * s, 3.0f * s, PV_LIME);
            }
        }
        else if (style == 2 || style == 3) // Analog / Racing Dial
        {
            const float R = 36.0f * s;
            const float dialCy = cy + 4.0f * s;
            MenuIcons::DrawCircleOutline(pDevice, cx, dialCy, R, 3.5f * s, COL_BORDER, 24);
            if (Config::ShowRpm())
            {
                const float startA = 2.356f;
                const float endA = startA + 3.4f;
                const int segs = 14;
                float px = cx + cosf(startA) * R;
                float py = dialCy + sinf(startA) * R;
                for (int i = 1; i <= segs; ++i)
                {
                    float a = startA + (endA - startA) * (static_cast<float>(i) / segs);
                    float nx = cx + cosf(a) * R;
                    float ny = dialCy + sinf(a) * R;
                    MenuIcons::DrawThickLine(pDevice, px, py, nx, ny, 3.5f * s, (style == 3) ? COL_ACCENT : COL_GREEN);
                    px = nx;
                    py = ny;
                }
            }
            RECT rcSpd = { static_cast<LONG>(cx - 40.0f * s), static_cast<LONG>(dialCy - 14.0f * s), static_cast<LONG>(cx + 40.0f * s), static_cast<LONG>(dialCy + 8.0f * s) };
            if (pTitleFont)
                pTitleFont->DrawTextA(nullptr, spdValStr, -1, &rcSpd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            RECT rcU = { static_cast<LONG>(cx - 40.0f * s), static_cast<LONG>(dialCy + 8.0f * s), static_cast<LONG>(cx + 40.0f * s), static_cast<LONG>(dialCy + 24.0f * s) };
            if (pSmallFont)
                pSmallFont->DrawTextA(nullptr, unitStr, -1, &rcU, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }
        else if (style == 6) // Linear Strip
        {
            const float stripW = 216.0f * s;
            const float sx = cx - stripW * 0.5f;
            const DWORD colCyan = D3DCOLOR_ARGB(255, 34, 211, 238);
            const DWORD colHot  = D3DCOLOR_ARGB(255, 255, 90, 77);

            RECT rcSpd = { static_cast<LONG>(sx), static_cast<LONG>(pvY + 10.0f * s), static_cast<LONG>(sx + 80.0f * s), static_cast<LONG>(pvY + 38.0f * s) };
            if (pTitleFont)
                pTitleFont->DrawTextA(nullptr, spdValStr, -1, &rcSpd, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

            RECT rcU = { static_cast<LONG>(sx + 48.0f * s), static_cast<LONG>(pvY + 14.0f * s), static_cast<LONG>(sx + 110.0f * s), static_cast<LONG>(pvY + 36.0f * s) };
            if (pSmallFont)
                pSmallFont->DrawTextA(nullptr, unitStr, -1, &rcU, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

            constexpr int pvBars = 28;
            const float step = stripW / static_cast<float>(pvBars);
            const float barW = step * 0.65f;
            const float baseY = pvY + 72.0f * s;
            for (int i = 0; i < pvBars; ++i)
            {
                const float frac = static_cast<float>(i) / static_cast<float>(pvBars);
                const float bh = (8.0f + frac * 18.0f) * s;
                const float bx = sx + static_cast<float>(i) * step;
                const bool on = (i < 17);
                const DWORD col = on ? ((frac > 0.82f) ? colHot : colCyan) : D3DCOLOR_ARGB(42, 255, 255, 255);
                DrawRoundedRect(pDevice, bx, baseY - bh, barW, bh, 1.0f * s, col);
            }

            if (Config::ShowFuel())
            {
                const float fy = pvY + 86.0f * s;
                DrawRoundedRect(pDevice, sx, fy, 96.0f * s, 3.0f * s, 1.5f * s, D3DCOLOR_ARGB(42, 255, 255, 255));
                DrawRoundedRect(pDevice, sx, fy, 68.0f * s, 3.0f * s, 1.5f * s, colCyan);
            }
            if (Config::ShowHealth())
            {
                const float hy = pvY + 95.0f * s;
                DrawRoundedRect(pDevice, sx, hy, 96.0f * s, 3.0f * s, 1.5f * s, D3DCOLOR_ARGB(42, 255, 255, 255));
                DrawRoundedRect(pDevice, sx, hy, 82.0f * s, 3.0f * s, 1.5f * s, D3DCOLOR_ARGB(255, 74, 222, 128));
            }
        }
        else if (style == 7) // Plain
        {
            const float boxW = 136.0f * s;
            const float bx = cx - boxW * 0.5f;
            const float rightX = bx + boxW;

            RECT rcSpd = { static_cast<LONG>(bx), static_cast<LONG>(pvY + 6.0f * s), static_cast<LONG>(rightX - 30.0f * s), static_cast<LONG>(pvY + 36.0f * s) };
            if (pTitleFont)
                pTitleFont->DrawTextA(nullptr, spdValStr, -1, &rcSpd, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

            RECT rcU = { static_cast<LONG>(rightX - 28.0f * s), static_cast<LONG>(pvY + 18.0f * s), static_cast<LONG>(rightX), static_cast<LONG>(pvY + 34.0f * s) };
            if (pSmallFont)
                pSmallFont->DrawTextA(nullptr, "km/h", -1, &rcU, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

            if (Config::ShowOdometer())
            {
                RECT rcOd = { static_cast<LONG>(bx), static_cast<LONG>(pvY + 36.0f * s), static_cast<LONG>(rightX), static_cast<LONG>(pvY + 50.0f * s) };
                if (pSmallFont)
                    pSmallFont->DrawTextA(nullptr, "012450 km", -1, &rcOd, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_DD_UNSEL);
            }

            float by = pvY + 58.0f * s;
            if (Config::ShowFuel())
            {
                RECT rcFl = { static_cast<LONG>(bx), static_cast<LONG>(by), static_cast<LONG>(rightX), static_cast<LONG>(by + 11.0f * s) };
                if (pSmallFont)
                {
                    pSmallFont->DrawTextA(nullptr, "FUEL", -1, &rcFl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                    pSmallFont->DrawTextA(nullptr, "62%", -1, &rcFl, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }
                MenuIcons::DrawFilledBox(pDevice, bx, by + 12.0f * s, boxW, 4.0f * s, D3DCOLOR_ARGB(140, 0, 0, 0));
                MenuIcons::DrawFilledBox(pDevice, bx, by + 12.0f * s, boxW * 0.62f, 4.0f * s, D3DCOLOR_ARGB(255, 255, 255, 255));
                by += 22.0f * s;
            }
            if (Config::ShowHealth())
            {
                RECT rcHp = { static_cast<LONG>(bx), static_cast<LONG>(by), static_cast<LONG>(rightX), static_cast<LONG>(by + 11.0f * s) };
                if (pSmallFont)
                {
                    pSmallFont->DrawTextA(nullptr, "CAR", -1, &rcHp, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                    pSmallFont->DrawTextA(nullptr, "80%", -1, &rcHp, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }
                MenuIcons::DrawFilledBox(pDevice, bx, by + 12.0f * s, boxW, 4.0f * s, D3DCOLOR_ARGB(140, 0, 0, 0));
                MenuIcons::DrawFilledBox(pDevice, bx, by + 12.0f * s, boxW * 0.80f, 4.0f * s, D3DCOLOR_ARGB(255, 255, 255, 255));
            }
        }
        else // Linear / GTA 6 Digital
        {
            RECT rcSpd = { static_cast<LONG>(cx - 90.0f * s), static_cast<LONG>(pvY + 18.0f * s), static_cast<LONG>(cx + 90.0f * s), static_cast<LONG>(pvY + 46.0f * s) };
            char lineBuf[32];
            sprintf_s(lineBuf, "%s %s", spdValStr, unitStr);
            if (pTitleFont)
                pTitleFont->DrawTextA(nullptr, lineBuf, -1, &rcSpd, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

            if (Config::ShowRpm())
            {
                MenuIcons::DrawFilledBox(pDevice, cx - 80.0f * s, pvY + 54.0f * s, 160.0f * s, 6.0f * s, COL_BORDER);
                MenuIcons::DrawFilledBox(pDevice, cx - 80.0f * s, pvY + 54.0f * s, 160.0f * 0.72f * s, 6.0f * s, COL_ACCENT);
            }

            char telBuf[64];
            sprintf_s(telBuf, "%s%s%s",
                Config::ShowHealth() ? "ENG 98%  " : "",
                Config::ShowFuel() ? "GAS 82%  " : "",
                Config::ShowOdometer() ? "12,450 KM" : "");
            RECT rcTel = { static_cast<LONG>(cx - 95.0f * s), static_cast<LONG>(pvY + 68.0f * s), static_cast<LONG>(cx + 95.0f * s), static_cast<LONG>(pvY + 92.0f * s) };
            if (pSmallFont)
                pSmallFont->DrawTextA(nullptr, telBuf, -1, &rcTel, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }
    }

    void CmdSpeedo(const char* param)
    {
        if (param && param[0] != '\0')
        {
            std::string arg(param);
            arg.erase(0, arg.find_first_not_of(" \t"));
            arg.erase(arg.find_last_not_of(" \t") + 1);
            std::transform(arg.begin(), arg.end(), arg.begin(), ::tolower);

            if (arg == "on" || arg == "1")
            {
                Config::SetEnabled(true);
                return;
            }
            else if (arg == "off" || arg == "0")
            {
                Config::SetEnabled(false);
                SampUtils::RestoreAllTextDrawCoords();
                return;
            }
        }
        SettingsMenu::Toggle();
    }
}

void SettingsMenu::Initialize()
{
    SampUtils::RegisterChatCommand("modspeedo", CmdSpeedo);
    SampUtils::RegisterChatCommand("speedomod", CmdSpeedo);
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
    s_isOpen = true;
    s_activeCategory = 0;
    g_openTick = GetTickCount();
    SampUtils::ToggleCursor(true);
    while (ShowCursor(TRUE) < 0);
    SetCursor(LoadCursor(NULL, IDC_ARROW));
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
        CPad* pad = CPad::GetPad(0);
        if (pad)
        {
            pad->DisablePlayerControls = 0;
            CPad::ClearMouseHistory();
        }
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

extern "C" __declspec(dllexport) void Moduri_OpenSpeedoSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseSpeedoSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsSpeedoSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
{
    if (!pDevice)
        return;
    RegisterInterFont();
    const char* fontFace = g_fontRegistered ? "Inter" : "Segoe UI";

    const int targetMainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
    const int targetTitleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
    const int targetSmallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);

    static int s_curFontH = 0;
    if (s_pFont && s_curFontH != targetMainH)
    {
        ReleaseFonts();
    }
    s_curFontH = targetMainH;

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

void SettingsMenu::OnLostDevice()
{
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

void SettingsMenu::DrawFilledRect(IDirect3DDevice9* pDevice, float x, float y, float w, float h, DWORD color)
{
    MenuIcons::DrawFilledBox(pDevice, x, y, w, h, color);
}

void SettingsMenu::DrawBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float thickness, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
    DrawFilledRect(pDevice, x, y, w, thickness, color);
    DrawFilledRect(pDevice, x, y + h - thickness, w, thickness, color);
    DrawFilledRect(pDevice, x, y + thickness, thickness, h - (thickness * 2.0f), color);
    DrawFilledRect(pDevice, x + w - thickness, y + thickness, thickness, h - (thickness * 2.0f), color);
}

void SettingsMenu::DrawTextString(ID3DXFont* pFont, const char* text, float x, float y, float w, float h, DWORD color, DWORD format)
{
    if (!pFont || !text || text[0] == '\0')
        return;
    RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h + 8.0f) };
    pFont->DrawTextA(nullptr, text, -1, &rc, format | DT_NOCLIP, color);
}

bool SettingsMenu::DrawSwitch(IDirect3DDevice9* pDevice, float x, float y, bool state, float mouseX, float mouseY, bool clicked)
{
    return DrawSnowyToggle(pDevice, s_pFont, "", state, x, y, 100.0f, 42.0f, mouseX, mouseY, false, clicked);
}

bool SettingsMenu::DrawDropdownCompact(IDirect3DDevice9* pDevice, const char* label, float x, float y, float w, float h, bool isOpen, float mouseX, float mouseY, bool clicked)
{
    return DrawSnowyDropdown(pDevice, s_pFont, label, x, y, w, h, isOpen, mouseX, mouseY, false, clicked);
}

bool SettingsMenu::DrawSliderCompact(IDirect3DDevice9* pDevice, float x, float y, float minVal, float maxVal, float& val, const char* formatStr, float mouseX, float mouseY, bool lmbDown, int sliderId)
{
    return DrawSnowySlider(pDevice, s_pFont, "", x, y, 240.0f, 42.0f, minVal, maxVal, val, formatStr, mouseX, mouseY, lmbDown, lmbDown, sliderId);
}

void SettingsMenu::DrawSummaryChip(IDirect3DDevice9* pDevice, const char* label, const char* value, float x, float y, float w, float h)
{
}

void SettingsMenu::DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy)
{
    const float s = std::clamp(g_uiScale, 0.85f, 2.2f);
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
    DrawArrowPoly(cx,        cy,        D3DCOLOR_ARGB(255, 255, 255, 255));
}

void SettingsMenu::Process()
{
    ModuriWelcome::Update(Config::GetIniPath().c_str());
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
        else
        {
            Toggle();
        }
        return;
    }

    SampUtils::ToggleCursor(true);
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
    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (pDevice)
    {
        Render(pDevice);
    }
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    Process();
    if (!s_isOpen || !pDevice)
        return;

    IDirect3DStateBlock9* pStateBlock = nullptr;
    if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &pStateBlock)) || !pStateBlock)
        return;
    pStateBlock->Capture();

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);
    g_uiScale = std::clamp(screenH / 1080.0f, 0.65f, 3.5f);

    EnsureFonts(pDevice, g_uiScale);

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
    static bool s_lmbWasDown = true;
    const bool justOpened = (GetTickCount() - g_openTick < 250);
    const bool lmbClicked = lmbDown && !s_lmbWasDown && !justOpened;
    const bool lmbReleased = !lmbDown && s_lmbWasDown;
    s_lmbWasDown = lmbDown;

    const int curStyle = std::clamp(Config::GetStyle(), 0, 7);
    const char* sNames[8] = {
        "Style: Linear",
        "Style: GTA 6 Digital",
        "Style: Classic Analog",
        "Style: Racing Dial",
        "Style: Lime Arc",
        "Style: Minimal Arc (Default)",
        "Style: Linear Strip",
        "Style: Plain"
    };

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
        if (ModuriNav::IsTabAvailable(m.tab, ModuriNav::ModuriTab::Speedo))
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
    const float gap = 9.0f * g_uiScale;
    const float titleH = 48.0f * g_uiScale;
    const float pvBlockH = 140.0f * g_uiScale;

    const bool styleSupportsRpm = (curStyle == 0 || curStyle == 1 || curStyle == 3);
    const float col1ContentH = (styleSupportsRpm ? 8.0f : 7.0f) * (btnH + gap);
    const float col2ContentH = 6.0f * (btnH + gap) + pvBlockH + gap;
    const float railContentH = static_cast<float>(ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Speedo, 6)) * (btnH + gap);
    const float bodyH = (std::max)(col1ContentH, (std::max)(col2ContentH, railContentH));
    const float winH = titleH + 30.0f * g_uiScale + bodyH + (btnH + gap) + 28.0f * g_uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    const bool popupOpen = (g_activeDropdown.id != 0);
    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, popupOpen,
        padX, splitGap, colGap, baseColW, titleH, g_uiScale,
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
    }

    const float closeAreaW = 42.0f * g_uiScale;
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

    // Window container
    DrawRoundedRect(pDevice, winX + 4.0f * g_uiScale, winY + 6.0f * g_uiScale, winW, winH, 6.0f * g_uiScale, COL_SHADOW);
    DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, COL_WIN_BG);
    DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, 1.0f * g_uiScale, COL_BORDER);

    auto finishAndExit = [&]() {
        pStateBlock->Apply();
        pStateBlock->Release();
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    };

    // Title Bar
    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * g_uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - Speedometer", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    const float cxCross = closeAreaX + closeAreaW * 0.5f;
    const float cyCross = winY + titleH * 0.5f;
    const DWORD crossCol = closeHover ? 0xFFFFFFFF : COL_MUTED;
    const float crossS = 6.0f * g_uiScale;
    MenuIcons::DrawThickLine(pDevice, cxCross - crossS, cyCross - crossS, cxCross + crossS, cyCross + crossS, 1.8f * g_uiScale, crossCol);
    MenuIcons::DrawThickLine(pDevice, cxCross + crossS, cyCross - crossS, cxCross - crossS, cyCross + crossS, 1.8f * g_uiScale, crossCol);
    if (closeHover && uiClicked)
    {
        Close();
        finishAndExit();
        return;
    }

    // =========================================================================
    // SINGLE-PAGE VIEW — Left Permanent Mods Rail + 2-Column Speedometer Settings
    // =========================================================================
    {
        MenuIcons::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
        const float sepX = winX + padX + railW + splitGap;
        MenuIcons::DrawFilledBox(pDevice, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

        const float secLabelY = winY + titleH + 8.0f * g_uiScale;
        const float rowsTopY = secLabelY + 22.0f * g_uiScale;
        const float rx = winX + padX;
        const float rightX = winX + rightAreaOffX;
        const float col1X = rightX;
        const float col2X = rightX + colW + colGap;

        bool railToggled = false;
        bool railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDevice, s_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, g_uiScale, railToggled, railBtnHovered);
        if (railToggled)
            g_activeDropdown.id = 0;

        if (s_pSmallFont)
        {
            RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "STYLE & POSITION", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

            RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "TELEMETRY & PREVIEW", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }

        const char* hoveredRailTip = (!popupOpen && !g_dragging && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredRailTipCy = secLabelY + 9.0f * g_uiScale;

        // 1. Left Permanent Mods Rail (with collapsible More settings)
        const int railMaxRows = (std::max)(6, static_cast<int>(bodyH / (btnH + gap)));
        if (ModuriNav::DrawLeftRail(
                pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Speedo,
                rx, rowsTopY, railW, btnH, gap, railMaxRows, railCollapsed,
                mouseX, mouseY, uiDown && !popupOpen, uiClicked && !popupOpen, g_uiScale,
                DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
                hoveredRailTip, hoveredRailTipCy))
        {
            finishAndExit();
            return;
        }

        // 2. Column 1: Style & Position (8 rows)
        float c1y = rowsTopY;

        {
            const bool isEn = Config::IsEnabled();
            if (DrawSnowyToggle(pDevice, s_pFont, "Speedometer", isEn, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetEnabled(!isEn);
                if (!Config::IsEnabled())
                    SampUtils::RestoreAllTextDrawCoords();
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        if (DrawSnowyDropdown(pDevice, s_pFont, sNames[curStyle], col1X, c1y, colW, btnH, g_activeDropdown.id == 1, mouseX, mouseY, uiDown, uiClicked))
        {
            if (g_activeDropdown.id == 1) g_activeDropdown.id = 0;
            else
            {
                g_activeDropdown.id = 1;
                g_activeDropdown.x = col1X;
                g_activeDropdown.y = c1y + btnH + 2.0f;
                g_activeDropdown.w = colW;
                g_activeDropdown.selectedIdx = curStyle;
                g_activeDropdown.items = { { sNames[0] }, { sNames[1] }, { sNames[2] }, { sNames[3] }, { sNames[4] }, { sNames[5] }, { sNames[6] }, { sNames[7] } };
            }
        }
        c1y += btnH + gap;

        if (styleSupportsRpm)
        {
            const bool showRpm = Config::ShowRpm();
            if (DrawSnowyToggle(pDevice, s_pFont, "RPM Arc", showRpm, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowRpm(!showRpm);
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        float curOffX = Config::GetOffsetX();
        float curOffY = Config::GetOffsetY();
        {
            int alignIdx = 0;
            if (curOffX == 40.0f && curOffY == 40.0f) alignIdx = 1;
            else if (curOffX == 120.0f && curOffY == 20.0f) alignIdx = 2;

            const char* alignNames[3] = {
                "Position: Bottom Right",
                "Position: Offset (40px)",
                "Position: Above Radar"
            };
            if (DrawSnowyDropdown(pDevice, s_pFont, alignNames[alignIdx], col1X, c1y, colW, btnH, g_activeDropdown.id == 3, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 3) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 3;
                    g_activeDropdown.x = col1X;
                    g_activeDropdown.y = c1y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = alignIdx;
                    g_activeDropdown.items = { { alignNames[0] }, { alignNames[1] }, { alignNames[2] } };
                }
            }
            c1y += btnH + gap;
        }

        if (DrawSnowySlider(pDevice, s_pFont, "Position X", col1X, c1y, colW, btnH, 0.0f, 300.0f, curOffX, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 2))
            Config::SetOffsetX(curOffX);
        c1y += btnH + gap;

        if (DrawSnowySlider(pDevice, s_pFont, "Position Y", col1X, c1y, colW, btnH, 0.0f, 200.0f, curOffY, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 3))
            Config::SetOffsetY(curOffY);
        c1y += btnH + gap;

        float curScale = Config::GetScale();
        if (DrawSnowySlider(pDevice, s_pFont, "Scale", col1X, c1y, colW, btnH, 0.60f, 2.00f, curScale, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 1))
            Config::SetScale(curScale);
        c1y += btnH + gap;

        {
            const bool showTip = ModuriWelcome::IsTipEnabled(Config::GetIniPath().c_str());
            if (DrawSnowyToggle(pDevice, s_pFont, "Startup Chat Tip", showTip, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                ModuriWelcome::SetTipEnabled(!showTip, Config::GetIniPath().c_str());
                ShowToast("Saved");
            }
        }

        // 3. Column 2: Telemetry (6 toggles) + One Shared Live Preview
        float c2y = rowsTopY;

        {
            const bool showHp = Config::ShowHealth();
            if (DrawSnowyToggle(pDevice, s_pFont, "Engine Health", showHp, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowHealth(!showHp);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool showFuel = Config::ShowFuel();
            if (DrawSnowyToggle(pDevice, s_pFont, "Fuel Level", showFuel, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowFuel(!showFuel);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool showFuelBar = Config::ShowFuelBar();
            if (DrawSnowyToggle(pDevice, s_pFont, "Fuel Bar", showFuelBar, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowFuelBar(!showFuelBar);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool showLights = Config::ShowLights();
            if (DrawSnowyToggle(pDevice, s_pFont, "Headlights Status", showLights, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowLights(!showLights);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool showOdo = Config::ShowOdometer();
            if (DrawSnowyToggle(pDevice, s_pFont, "Odometer (Total KM)", showOdo, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowOdometer(!showOdo);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool hideServer = Config::HideServerSpeedo();
            if (DrawSnowyToggle(pDevice, s_pFont, "Hide Server Speedo", hideServer, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetHideServerSpeedo(!hideServer);
                if (!Config::HideServerSpeedo())
                    SampUtils::RestoreAllTextDrawCoords();
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        // Single Shared Live Preview
        DrawSpeedoPreviewBox(pDevice, s_pTitleFont, s_pFont, s_pSmallFont, col2X, c2y, colW);

        // 4. Bottom Action Row + Footer
        const float actionY = rowsTopY + bodyH;
        if (DrawSnowyButton(pDevice, s_pFont, "Reset to Defaults", col1X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
        {
            Config::ResetToDefaults();
            g_activeDropdown.id = 0;
            ShowToast("Saved");
        }

        if (DrawSnowyButton(pDevice, s_pFont, "Close", col2X, actionY, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
        {
            Close();
            finishAndExit();
            return;
        }

        const float footY = winY + winH - 28.0f * g_uiScale;
        RECT rcMuted = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * g_uiScale) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /modspeedo  /mods", -1, &rcMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * g_uiScale, hoveredRailTipCy, g_uiScale);
    }

    // =========================================================================
    // FLOATING DROPDOWN POPUP (#ddlist)
    // =========================================================================
    if (g_activeDropdown.id != 0 && !g_activeDropdown.items.empty())
    {
        const float itemH = 42.0f * g_uiScale;
        const float popupH = static_cast<float>(g_activeDropdown.items.size()) * itemH + 4.0f * g_uiScale;
        float popupY = g_activeDropdown.y;
        if (popupY + popupH > screenH - 10.0f)
            popupY = g_activeDropdown.y - btnH - 4.0f * g_uiScale - popupH;

        DrawRoundedRect(pDevice, g_activeDropdown.x + 2.0f * g_uiScale, popupY + 3.0f * g_uiScale, g_activeDropdown.w, popupH, 3.0f * g_uiScale, COL_SHADOW);
        DrawRoundedRect(pDevice, g_activeDropdown.x, popupY, g_activeDropdown.w, popupH, 3.0f * g_uiScale, COL_BTN);
        DrawRoundedBorder(pDevice, g_activeDropdown.x, popupY, g_activeDropdown.w, popupH, 3.0f * g_uiScale, 1.0f * g_uiScale, COL_ACCENT);

        bool clickedItem = false;
        for (size_t k = 0; k < g_activeDropdown.items.size(); ++k)
        {
            const float iy = popupY + 2.0f * g_uiScale + static_cast<float>(k) * itemH;
            const bool itemHov = (mouseX >= g_activeDropdown.x + 2.0f * g_uiScale && mouseX <= g_activeDropdown.x + g_activeDropdown.w - 2.0f * g_uiScale &&
                                  mouseY >= iy && mouseY <= iy + itemH);
            const bool isSelected = (static_cast<int>(k) == g_activeDropdown.selectedIdx);
            const float rowX = g_activeDropdown.x + 4.0f * g_uiScale;
            const float rowW = g_activeDropdown.w - 8.0f * g_uiScale;
            const float rowY = iy + 1.5f * g_uiScale;
            const float rowH = itemH - 3.0f * g_uiScale;

            if (isSelected)
            {
                DrawRoundedRect(pDevice, rowX, rowY, rowW, rowH, 3.0f * g_uiScale, itemHov ? COL_DD_SEL_H : COL_DD_SEL);
                DrawRoundedRect(pDevice, rowX + 3.0f * g_uiScale, iy + 7.0f * g_uiScale, 3.0f * g_uiScale, itemH - 14.0f * g_uiScale, 1.5f * g_uiScale, COL_ACCENT);
            }
            else if (itemHov)
            {
                DrawRoundedRect(pDevice, rowX, rowY, rowW, rowH, 3.0f * g_uiScale, COL_BTN_H);
            }

            const auto& di = g_activeDropdown.items[k];
            float itemTxtX = g_activeDropdown.x + 16.0f * g_uiScale;
            if (di.modIconType >= 0)
            {
                DrawModIconByType(pDevice, di.modIconType, g_activeDropdown.x + 25.0f * g_uiScale, iy + itemH * 0.5f, isSelected ? COL_ACCENT : COL_MUTED);
                itemTxtX = g_activeDropdown.x + 44.0f * g_uiScale;
            }

            RECT rcItem = {
                static_cast<LONG>(itemTxtX),
                static_cast<LONG>(iy),
                static_cast<LONG>(g_activeDropdown.x + g_activeDropdown.w - 34.0f * g_uiScale),
                static_cast<LONG>(iy + itemH)
            };
            if (s_pFont)
                s_pFont->DrawTextA(nullptr, di.label.c_str(), -1, &rcItem, DT_LEFT | DT_VCENTER | DT_SINGLELINE, (isSelected || itemHov) ? COL_TEXT : COL_DD_UNSEL);
            if (isSelected)
                MenuIcons::DrawIconCheck(pDevice, g_activeDropdown.x + g_activeDropdown.w - 20.0f * g_uiScale, iy + itemH * 0.5f, COL_ACCENT, g_uiScale);

            if (itemHov && lmbClicked)
            {
                const int ddId = g_activeDropdown.id;
                const DropdownItem chosen = di;
                g_activeDropdown.id = 0;
                clickedItem = true;
                ApplyDropdownChoice(ddId, static_cast<int>(k), chosen);
                Config::Save();
                if (!s_isOpen)
                {
                    pStateBlock->Apply();
                    pStateBlock->Release();
                    *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
                    *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                    *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                    *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                    *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                    return;
                }
                break;
            }
        }

        const bool dropdownJustOpened = (g_activeDropdown.id != 0 && g_activeDropdown.id != initialDropdownId);
        if (lmbClicked && !clickedItem && !dropdownJustOpened)
        {
            const bool insidePopup = (mouseX >= g_activeDropdown.x && mouseX <= g_activeDropdown.x + g_activeDropdown.w &&
                                      mouseY >= popupY && mouseY <= popupY + popupH);
            if (!insidePopup)
            {
                g_activeDropdown.id = 0;
            }
        }
    }

    // Toast notification
    const DWORD nowTick = GetTickCount();
    if (!g_toastText.empty() && (nowTick - g_toastTick < 1000))
    {
        RECT rcCalc = { 0, 0, 0, 0 };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float minW  = 120.0f * g_uiScale;
        const float toastW = (std::max)(minW, textW + 36.0f * g_uiScale);
        const float toastH = 34.0f * g_uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * g_uiScale;
        DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * g_uiScale, COL_BTN_H);
        DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * g_uiScale, 1.0f * g_uiScale, COL_ACCENT);
        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (s_pSmallFont)
            s_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    DrawCursor(pDevice, mouseX, mouseY);

    pStateBlock->Apply();
    pStateBlock->Release();

    *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
    *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
}
