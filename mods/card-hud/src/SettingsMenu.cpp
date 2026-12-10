#include "SettingsMenu.h"
#include "Config.h"
#include "CardHud.h"
#include "SampUtils.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "ModuriNav.h"
#include "ModuriWelcome.h"
#include "MenuIcons.h"
#include "PerfLog.h"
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
int SettingsMenu::s_activeCategory = 0; // 0 = Main Page, 1 = Layout & Style, 2 = Info Shown, 3 = Mascot/Fist & Box, 4 = Clock, Weather & FPS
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

    struct TexVertex2D
    {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    constexpr DWORD FVF_TEX2D = (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);

    // Exact 1:1 Claude Design / SnowyMoon Compact Tokens:
    // --bg:#0b0b12; --btn:#050509; --btn-h:#15151f; --border:#23232f;
    // --text:#e8e8f0; --muted:#9a9ab0; --thumb:#3b3b5e; --thumb-h:#4a4a78; --accent:#8b5cf6;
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

    bool g_sampCmdRegistered = false;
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
    int g_activeSlider = 0;
    IDirect3DStateBlock9* g_pMenuStateBlock = nullptr;

    void ReleaseMenuStateBlock()
    {
        if (g_pMenuStateBlock)
        {
            g_pMenuStateBlock->Release();
            g_pMenuStateBlock = nullptr;
        }
    }

    void ShowToast(const char* msg = "Saved")
    {
        g_toastText = msg ? msg : "Saved";
        g_toastTick = GetTickCount();
    }

    struct DropdownItem
    {
        std::string label;
        DWORD swatchColor = 0;
        bool hasSwatch = false;
        int modIconType = -1; // 0=HUD, 1=Speedo, 2=Map, 3=Overwatch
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
        case 1: // HUD Style
            {
                int oldStyle = Config::GetHudStyle();
                Config::SetHudStyle(selectedIdx, false);
                float oldDefX = (oldStyle == 3) ? 18.0f : 38.0f;
                float oldDefY = (oldStyle == 3) ? 12.0f : 24.0f;
                float newDefX = (selectedIdx == 3) ? 18.0f : 38.0f;
                float newDefY = (selectedIdx == 3) ? 12.0f : 24.0f;
                if (Config::GetOffsetX() == oldDefX && Config::GetOffsetY() == oldDefY)
                {
                    Config::SetOffsetX(newDefX, false);
                    Config::SetOffsetY(newDefY, false);
                }
                if (selectedIdx == 3 && oldStyle != 3)
                {
                    Config::SetScale(1.52f, false);
                    CardHud::TriggerRpgSheen();
                    CardHud::TriggerRpgBorderSweep();
                }
                else if (selectedIdx == 2 && oldStyle != 2)
                {
                    Config::SetScale(1.00f, false);
                }
                else if (selectedIdx != 3 && oldStyle == 3)
                {
                    Config::SetScale(1.15f, false);
                }
                Config::Save();
                ShowToast("Saved");
            }
            break;
        case 2: // Fist Icon Style
            Config::SetFistStyle(selectedIdx);
            ShowToast("Saved");
            break;
        case 5: // FPS Position
            Config::SetFpsPosition(selectedIdx);
            ShowToast("Saved");
            break;
        case 6: // FPS Size
            Config::SetFpsSize(selectedIdx);
            ShowToast("Saved");
            break;
        case 7: // RPG Mascot Style
            Config::SetRpgMascotStyle(selectedIdx);
            CardHud::TriggerRpgSheen();
            CardHud::TriggerRpgBorderSweep();
            ShowToast("Saved");
            break;
        case 8: // RPG Mascot Animation Mode
            Config::SetRpgAnimMode(selectedIdx);
            if (selectedIdx == 1 || selectedIdx == 2 || selectedIdx == 4) CardHud::TriggerRpgBorderSweep();
            if (selectedIdx == 3 || selectedIdx == 4) CardHud::TriggerRpgSheen();
            ShowToast("Saved");
            break;
        case 9: // HP & Armour Bar Mode
            Config::SetHpArmourBarMode(selectedIdx);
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
        static bool s_lutInit = false;
        static float s_qCos[segs + 1]{};
        static float s_qSin[segs + 1]{};
        if (!s_lutInit)
        {
            const float halfPi = 1.5707963268f;
            for (int i = 0; i <= segs; ++i)
            {
                float a = (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                s_qCos[i] = cosf(a);
                s_qSin[i] = sinf(a);
            }
            s_lutInit = true;
        }

        MenuVertex2D verts[(segs + 1) * 4 + 2];
        int vIdx = 0;
        verts[vIdx++] = { x + w * 0.5f, y + h * 0.5f, 0.0f, 1.0f, color };

        const float cx[4] = { x + w - r, x + w - r, x + r,     x + r     };
        const float cy[4] = { y + r,     y + h - r, y + h - r, y + r     };
        for (int i = 0; i <= segs; ++i) verts[vIdx++] = { cx[0] + s_qSin[i] * r, cy[0] - s_qCos[i] * r, 0.0f, 1.0f, color };
        for (int i = 0; i <= segs; ++i) verts[vIdx++] = { cx[1] + s_qCos[i] * r, cy[1] + s_qSin[i] * r, 0.0f, 1.0f, color };
        for (int i = 0; i <= segs; ++i) verts[vIdx++] = { cx[2] - s_qSin[i] * r, cy[2] + s_qCos[i] * r, 0.0f, 1.0f, color };
        for (int i = 0; i <= segs; ++i) verts[vIdx++] = { cx[3] - s_qCos[i] * r, cy[3] - s_qSin[i] * r, 0.0f, 1.0f, color };
        verts[vIdx++] = verts[1];

        pDevice->SetTexture(0, nullptr);
        pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, static_cast<UINT>(vIdx - 2), verts, sizeof(MenuVertex2D));
    }

    void DrawRoundedBorder(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float r, float thickness, DWORD color)
    {
        if (!pDevice || w <= 0.0f || h <= 0.0f || thickness <= 0.0f) return;
        r = std::min(r, std::min(w * 0.5f, h * 0.5f));
        constexpr int segs = 6;
        constexpr int totalPts = (segs + 1) * 4;
        static bool s_lutInit = false;
        static float s_qCos[segs + 1]{};
        static float s_qSin[segs + 1]{};
        if (!s_lutInit)
        {
            const float halfPi = 1.5707963268f;
            for (int i = 0; i <= segs; ++i)
            {
                float a = (static_cast<float>(i) / static_cast<float>(segs)) * halfPi;
                s_qCos[i] = cosf(a);
                s_qSin[i] = sinf(a);
            }
            s_lutInit = true;
        }

        MenuVertex2D verts[(totalPts + 1) * 2];
        const float rIn = std::max(0.0f, r - thickness);

        struct Corner { float cxOut, cyOut, cxIn, cyIn; };
        const Corner corners[4] = {
            { x + w - r, y + r,     x + w - thickness - rIn, y + thickness + rIn     },
            { x + w - r, y + h - r, x + w - thickness - rIn, y + h - thickness - rIn },
            { x + r,     y + h - r, x + thickness + rIn,     y + h - thickness - rIn },
            { x + r,     y + r,     x + thickness + rIn,     y + thickness + rIn     }
        };

        int idx = 0;
        for (int c = 0; c < 4; ++c)
        {
            for (int i = 0; i <= segs; ++i)
            {
                float ca = 0.0f, sa = 0.0f;
                if (c == 0)      { ca =  s_qSin[i]; sa = -s_qCos[i]; }
                else if (c == 1) { ca =  s_qCos[i]; sa =  s_qSin[i]; }
                else if (c == 2) { ca = -s_qSin[i]; sa =  s_qCos[i]; }
                else             { ca = -s_qCos[i]; sa = -s_qSin[i]; }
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
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, static_cast<UINT>(totalPts * 2), verts, sizeof(MenuVertex2D));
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

    // .btn (42px tall, 3px rounded, #050509 bg, #23232f border, #15151f hover)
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

                MenuIcons::DrawThickLine(pDevice, startX + 0.5f, arrowCy, startX + arrowW, arrowCy, 1.6f * g_uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy + 0.3f, startX + 5.5f * g_uiScale, arrowCy - 5.0f * g_uiScale, 1.6f * g_uiScale, COL_TEXT);
                MenuIcons::DrawThickLine(pDevice, startX, arrowCy - 0.3f, startX + 5.5f * g_uiScale, arrowCy + 5.0f * g_uiScale, 1.6f * g_uiScale, COL_TEXT);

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

    // Toggle button ("<Label> Enabled" / "<Label> Disabled")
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

    // .btn.dd (42px tall, optional 14x14 swatch or mod icon on left, text left, ▼ triangle right)
    bool DrawSnowyDropdown(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* curText, float x, float y, float w, float h, bool isOpen, float mouseX, float mouseY, bool lmbDown, bool uiClicked, bool hasSwatch = false, DWORD swatchCol = 0, int modIconType = -1)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : ((hovered || isOpen) ? COL_BTN_H : COL_BTN);
        const DWORD borCol = isOpen ? COL_ACCENT : (hovered ? D3DCOLOR_ARGB(255, 56, 58, 82) : COL_BORDER);
        const float rad = 3.0f * g_uiScale;
        DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * g_uiScale, borCol);

        float textLeft = x + 14.0f * g_uiScale;
        if (hasSwatch)
        {
            DrawRoundedRect(pDevice, x + 12.0f * g_uiScale, y + (h - 16.0f * g_uiScale) * 0.5f, 16.0f * g_uiScale, 16.0f * g_uiScale, 2.0f * g_uiScale, (swatchCol & 0x00FFFFFF) | 0xFF000000);
            DrawRoundedBorder(pDevice, x + 12.0f * g_uiScale, y + (h - 16.0f * g_uiScale) * 0.5f, 16.0f * g_uiScale, 16.0f * g_uiScale, 2.0f * g_uiScale, 1.0f * g_uiScale, D3DCOLOR_ARGB(180, 0, 0, 0));
            textLeft = x + 38.0f * g_uiScale;
        }
        else if (modIconType >= 0)
        {
            DrawModIconByType(pDevice, modIconType, x + 24.0f * g_uiScale, y + h * 0.5f, COL_ACCENT);
            textLeft = x + 44.0f * g_uiScale;
        }

        RECT rc = { static_cast<LONG>(textLeft), static_cast<LONG>(y), static_cast<LONG>(x + w - 30.0f * g_uiScale), static_cast<LONG>(y + h) };
        if (pFont && curText)
            pFont->DrawTextA(nullptr, curText, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_TEXT);

        const float triCx = x + w - 18.0f * g_uiScale;
        const float triCy = y + h * 0.5f;
        MenuVertex2D tri[3];
        if (isOpen)
        {
            tri[0] = { triCx,                       triCy - 4.5f * g_uiScale, 0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + 5.5f * g_uiScale,   triCy + 4.5f * g_uiScale, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx - 5.5f * g_uiScale,   triCy + 4.5f * g_uiScale, 0.0f, 1.0f, COL_TEXT };
        }
        else
        {
            tri[0] = { triCx - 5.5f * g_uiScale,   triCy - 4.0f * g_uiScale, 0.0f, 1.0f, COL_TEXT };
            tri[1] = { triCx + 5.5f * g_uiScale,   triCy - 4.0f * g_uiScale, 0.0f, 1.0f, COL_TEXT };
            tri[2] = { triCx,                       triCy + 5.0f * g_uiScale, 0.0f, 1.0f, COL_TEXT };
        }
        pDevice->SetTexture(0, nullptr);
        pDevice->SetFVF(FVF_MENU2D);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(MenuVertex2D));
        return (hovered && uiClicked);
    }

    // .slider (42px tall, .name 112px left, .track flex:1 42px tall, 36px wide #3b3b5e thumb, value centered)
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
        if (hovered && lmbClicked && g_activeSlider == 0)
            g_activeSlider = sliderId;

        bool changed = false;
        if (g_activeSlider == sliderId)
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
                g_activeSlider = 0;
                Config::Save();
                ShowToast("Saved");
            }
        }

        const bool isActive = (g_activeSlider == sliderId);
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
}

void SettingsMenu::Initialize()
{
    s_opened = false;
    s_activeCategory = 0;
    g_activeDropdown.id = 0;
}

void SettingsMenu::Shutdown()
{
    if (s_opened)
    {
        SampUtils::ToggleCursor(false);
    }
    ReleaseMenuStateBlock();
    ReleaseFonts();
    ModuriNav::detail::Shutdown();
    g_activeSlider = 0;
    s_opened = false;
}

bool SettingsMenu::IsOpen()
{
    return s_opened;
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
        g_activeDropdown.id = 0;
        g_activeSlider = 0;
        PerfLog::RefreshEnabled();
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

extern "C" __declspec(dllexport) void Moduri_OpenHudSettings(float x, float y)
{
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_CloseHudSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsHudSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::OnLostDevice()
{
    ReleaseMenuStateBlock();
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

void SettingsMenu::DrawTexturedRect(IDirect3DDevice9* pDevice, IDirect3DTexture9* pTexture, float x, float y, float w, float h, DWORD color)
{
    if (!pDevice || !pTexture || w <= 0.0f || h <= 0.0f) return;
    TexVertex2D tv[4] = {
        { x,     y,     0.0f, 1.0f, color, 0.0f, 0.0f },
        { x + w, y,     0.0f, 1.0f, color, 1.0f, 0.0f },
        { x,     y + h, 0.0f, 1.0f, color, 0.0f, 1.0f },
        { x + w, y + h, 0.0f, 1.0f, color, 1.0f, 1.0f }
    };
    pDevice->SetTexture(0, pTexture);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    pDevice->SetFVF(FVF_TEX2D);
    pDevice->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, tv, sizeof(TexVertex2D));
    pDevice->SetTexture(0, nullptr);
    pDevice->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    pDevice->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    pDevice->SetFVF(FVF_MENU2D);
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

bool SettingsMenu::DrawSliderCompact(IDirect3DDevice9* pDevice, float x, float y, float minVal, float maxVal, float& val, const char* formatStr, float mouseX, float mouseY, bool lmbDown, bool lmbClicked, int sliderId)
{
    return DrawSnowySlider(pDevice, s_pFont, "", x, y, 240.0f, 42.0f, minVal, maxVal, val, formatStr, mouseX, mouseY, lmbDown, lmbClicked, sliderId);
}

void SettingsMenu::DrawSummaryChip(IDirect3DDevice9* pDevice, const char* label, const char* value, float x, float y, float w, float h)
{
}

void SettingsMenu::DrawCursor(IDirect3DDevice9* pDevice, float cx, float cy)
{
    if (!pDevice) return;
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
    DrawArrowPoly(cx + 1.0f * s, cy + 1.0f * s, D3DCOLOR_ARGB(120, 0, 0, 0));
    DrawArrowPoly(cx - 1.0f * s, cy,            D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx + 1.0f * s, cy,            D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx,            cy - 1.0f * s, D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx,            cy + 1.0f * s, D3DCOLOR_ARGB(255, 0, 0, 0));
    DrawArrowPoly(cx,            cy,            D3DCOLOR_ARGB(255, 255, 255, 255));
}

void SettingsMenu::TryRegisterSampCommand()
{
    if (g_sampCmdRegistered)
        return;
    auto hudCmd = [](const char*) {
        SettingsMenu::Toggle();
    };
    if (SampUtils::RegisterChatCommand("cardhud", hudCmd))
    {
        SampUtils::RegisterChatCommand("hudmod", hudCmd);
        SampUtils::RegisterChatCommand("modhud", hudCmd);
        SampUtils::RegisterChatCommand("card", hudCmd);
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
    if (!ModuriWelcome::IsDone())
        ModuriWelcome::Update(Config::GetIniPath().c_str());
    const DWORD now = GetTickCount();
    if (!s_opened)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        if (g_activeDropdown.id != 0)
        {
            g_activeDropdown.id = 0;
        }
        else if (s_activeCategory != 0)
        {
            s_activeCategory = 0;
        }
        else
        {
            Toggle();
        }
        return;
    }

    static DWORD s_lastCursorSync = 0;
    if (now - s_lastCursorSync > 250)
    {
        s_lastCursorSync = now;
        SampUtils::ToggleCursor(true);
    }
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
    Process();
    if (!s_opened)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);

    const float baseScreenH = 1080.0f;
    g_uiScale = std::clamp(screenH / baseScreenH, 0.65f, 3.5f);

    EnsureFonts(pDevice, g_uiScale);

    if (!g_pMenuStateBlock)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &g_pMenuStateBlock)) || !g_pMenuStateBlock)
            return;
    }
    g_pMenuStateBlock->Capture();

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

    const int curHudStyle = std::clamp(Config::GetHudStyle(), 0, 3);
    const char* hudStyleNames[4] = {
        "Style: Standard Card",
        "Style: Minimalist (Arizona)",
        "Style: GTA 6 (Vice)",
        "Style: RPG Compact"
    };

    // =========================================================================
    // RESPONSIVE RESOLUTION-SCALED DESIGN (MODURI.RO DARK OLED SYSTEM)
    // Single-Page Card HUD layout with permanent Left Mods Sidebar
    // =========================================================================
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

    const int col1Rows = 9;
    const int hasStaminaOpt = (curHudStyle == 1 || curHudStyle == 2) ? 1 : 0;
    const int col2Rows = (Config::ShowFPS() ? 8 : 4) + hasStaminaOpt;
    const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Hud, (std::max)(col1Rows, col2Rows));
    const float winH = titleH + 30.0f * g_uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * g_uiScale;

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

    // Window container (#win: rounded box, shadow + bg + border)
    DrawRoundedRect(pDevice, winX + 4.0f * g_uiScale, winY + 6.0f * g_uiScale, winW, winH, 6.0f * g_uiScale, COL_SHADOW);
    DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, COL_WIN_BG);
    DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * g_uiScale, 1.0f * g_uiScale, COL_BORDER);

    auto finishAndExit = [&]() {
        if (g_pMenuStateBlock)
            g_pMenuStateBlock->Apply();
        *reinterpret_cast<unsigned*>(0x8E2440) = 0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450) = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    };

    // Title bar
    RECT rcTitle = { static_cast<LONG>(winX + 16.0f * g_uiScale), static_cast<LONG>(winY), static_cast<LONG>(winX + winW - closeAreaW), static_cast<LONG>(winY + titleH) };
    if (s_pTitleFont)
        s_pTitleFont->DrawTextA(nullptr, "Settings - Card HUD", -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

    // Close button
    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    const float cxCross = closeAreaX + closeAreaW * 0.5f;
    const float cyCross = winY + titleH * 0.5f;
    const DWORD crossCol = closeHover ? 0xFFFFFFFF : COL_MUTED;
    MenuIcons::DrawThickLine(pDevice, cxCross - 6.0f * g_uiScale, cyCross - 6.0f * g_uiScale, cxCross + 6.0f * g_uiScale, cyCross + 6.0f * g_uiScale, 1.8f * g_uiScale, crossCol);
    MenuIcons::DrawThickLine(pDevice, cxCross + 6.0f * g_uiScale, cyCross - 6.0f * g_uiScale, cxCross - 6.0f * g_uiScale, cyCross + 6.0f * g_uiScale, 1.8f * g_uiScale, crossCol);
    if (closeHover && uiClicked)
    {
        Close();
        finishAndExit();
        return;
    }

    // =========================================================================
    // SINGLE-PAGE VIEW — Left Permanent Mods Rail + 2-Column Card HUD Settings
    // =========================================================================
    {
        // Top hairline divider & full-height sidebar divider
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
            s_pSmallFont->DrawTextA(nullptr, "LAYOUT & APPEARANCE", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

            RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * g_uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * g_uiScale) };
            s_pSmallFont->DrawTextA(nullptr, "CLOCK & FPS", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }

        const char* hoveredRailTip = (!popupOpen && !g_dragging && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredRailTipCy = secLabelY + 9.0f * g_uiScale;

        // 1. Left Permanent Mods Rail (with collapsible More settings)
        if (ModuriNav::DrawLeftRail(
                pDevice, s_pFont, s_pSmallFont, ModuriNav::ModuriTab::Hud,
                rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
                mouseX, mouseY, uiDown && !popupOpen, uiClicked && !popupOpen, g_uiScale,
                DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
                hoveredRailTip, hoveredRailTipCy))
        {
            finishAndExit();
            return;
        }

        // 2. Column 1: Layout & Appearance
        float c1y = rowsTopY;

        {
            const bool isEn = Config::IsEnabled();
            if (DrawSnowyToggle(pDevice, s_pFont, "Card HUD", isEn, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetEnabled(!isEn);
                CardHud::Update();
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        if (DrawSnowyDropdown(pDevice, s_pFont, hudStyleNames[curHudStyle], col1X, c1y, colW, btnH, g_activeDropdown.id == 1, mouseX, mouseY, uiDown, uiClicked))
        {
            if (g_activeDropdown.id == 1) g_activeDropdown.id = 0;
            else
            {
                g_activeDropdown.id = 1;
                g_activeDropdown.x = col1X;
                g_activeDropdown.y = c1y + btnH + 2.0f;
                g_activeDropdown.w = colW;
                g_activeDropdown.selectedIdx = curHudStyle;
                g_activeDropdown.items = {
                    { hudStyleNames[0] }, { hudStyleNames[1] }, { hudStyleNames[2] }, { hudStyleNames[3] }
                };
            }
        }
        c1y += btnH + gap;

        float curOffX = Config::GetOffsetX();
        if (DrawSnowySlider(pDevice, s_pFont, "Position X", col1X, c1y, colW, btnH, 0.0f, 300.0f, curOffX, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 2))
            Config::SetOffsetX(curOffX, false);
        c1y += btnH + gap;

        float curOffY = Config::GetOffsetY();
        if (DrawSnowySlider(pDevice, s_pFont, "Position Y", col1X, c1y, colW, btnH, 0.0f, 200.0f, curOffY, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 3))
            Config::SetOffsetY(curOffY, false);
        c1y += btnH + gap;

        float curScale = Config::GetScale();
        if (DrawSnowySlider(pDevice, s_pFont, "Scale", col1X, c1y, colW, btnH, 0.60f, 2.25f, curScale, "%.2fx", mouseX, mouseY, uiDown, uiClicked, 1))
            Config::SetScale(curScale, false);
        c1y += btnH + gap;

        if (curHudStyle == 3)
        {
            const char* rpgNames[Config::NUM_RPG_MASCOT_STYLES] = {
                "Mascot: 1. Cyber Hood", "Mascot: 2. Vice Crest", "Mascot: 3. Street Grove",
                "Mascot: 4. Crimson Boss", "Mascot: 5. Street Purple", "Mascot: 6. Fist Shield",
                "Mascot: 7. Frozen Red", "Mascot: 8. Frozen Ice", "Mascot: 9. Santa Street"
            };
            int curRpgStyle = std::clamp(Config::GetRpgMascotStyle(), 0, Config::NUM_RPG_MASCOT_STYLES - 1);
            if (DrawSnowyDropdown(pDevice, s_pFont, rpgNames[curRpgStyle], col1X, c1y, colW, btnH, g_activeDropdown.id == 7, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 7) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 7;
                    g_activeDropdown.x = col1X;
                    g_activeDropdown.y = c1y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = curRpgStyle;
                    g_activeDropdown.items.clear();
                    for (int k = 0; k < Config::NUM_RPG_MASCOT_STYLES; ++k)
                        g_activeDropdown.items.push_back({ rpgNames[k] });
                }
            }
            c1y += btnH + gap;

            const char* animNames[Config::NUM_RPG_ANIM_MODES] = {
                "Animation: Off", "Animation: Border Tracer", "Animation: Border Sweep",
                "Animation: Body Sheen", "Animation: Both (Border + Sheen)"
            };
            int curAnim = std::clamp(Config::GetRpgAnimMode(), 0, Config::NUM_RPG_ANIM_MODES - 1);
            if (DrawSnowyDropdown(pDevice, s_pFont, animNames[curAnim], col1X, c1y, colW, btnH, g_activeDropdown.id == 8, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 8) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 8;
                    g_activeDropdown.x = col1X;
                    g_activeDropdown.y = c1y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = curAnim;
                    g_activeDropdown.items.clear();
                    for (int k = 0; k < Config::NUM_RPG_ANIM_MODES; ++k)
                        g_activeDropdown.items.push_back({ animNames[k] });
                }
            }
            c1y += btnH + gap;
        }
        else
        {
            const char* fistNames[Config::NUM_FIST_STYLES] = {
                "Fist: 1. Classic SA", "Fist: 2. Red Fist", "Fist: 3. Combat",
                "Fist: 4. Front Punch", "Fist: 5. Paint Drip", "Fist: 6. Blood Drip",
                "Fist: 7. Winter Snow"
            };
            int curFStyle = std::clamp(Config::GetFistStyle(), 0, Config::NUM_FIST_STYLES - 1);
            if (DrawSnowyDropdown(pDevice, s_pFont, fistNames[curFStyle], col1X, c1y, colW, btnH, g_activeDropdown.id == 2, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 2) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 2;
                    g_activeDropdown.x = col1X;
                    g_activeDropdown.y = c1y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = curFStyle;
                    g_activeDropdown.items.clear();
                    for (int k = 0; k < Config::NUM_FIST_STYLES; ++k)
                        g_activeDropdown.items.push_back({ fistNames[k] });
                }
            }
            c1y += btnH + gap;

            const bool showBox = Config::ShowWeaponBox();
            if (DrawSnowyToggle(pDevice, s_pFont, "Dark Weapon Box", showBox, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowWeaponBox(!showBox);
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        {
            const bool isRpg = (curHudStyle == 3);
            const bool showW = isRpg ? Config::ShowWeatherRpg() : Config::ShowWeather();
            if (DrawSnowyToggle(pDevice, s_pFont, "Weather Icon", showW, col1X, c1y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                if (isRpg) Config::SetShowWeatherRpg(!showW);
                else Config::SetShowWeather(!showW);
                ShowToast("Saved");
            }
            c1y += btnH + gap;
        }

        {
            const char* barModeNames[Config::NUM_BAR_MODES] = {
                "Bars: Separate (2 Rows)",
                "Bars: Twin Strips (Merged)",
                "Bars: Single 50/50 Bar"
            };
            int curBarMode = std::clamp(Config::GetHpArmourBarMode(), 0, Config::NUM_BAR_MODES - 1);
            if (DrawSnowyDropdown(pDevice, s_pFont, barModeNames[curBarMode], col1X, c1y, colW, btnH, g_activeDropdown.id == 9, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 9) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 9;
                    g_activeDropdown.x = col1X;
                    g_activeDropdown.y = c1y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = curBarMode;
                    g_activeDropdown.items.clear();
                    for (int k = 0; k < Config::NUM_BAR_MODES; ++k)
                        g_activeDropdown.items.push_back({ barModeNames[k] });
                }
            }
            c1y += btnH + gap;
        }

        // 3. Column 2: Clock & FPS (4 base + 4 FPS rows)
        float c2y = rowsTopY;

        {
            const bool showSec = Config::ShowClockSeconds();
            if (DrawSnowyToggle(pDevice, s_pFont, "Clock Seconds", showSec, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowClockSeconds(!showSec);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool hideClk = Config::HideServerClock();
            if (DrawSnowyToggle(pDevice, s_pFont, "Hide Server Clock", hideClk, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetHideServerClock(!hideClk);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool showTip = ModuriWelcome::IsTipEnabled(Config::GetIniPath().c_str());
            if (DrawSnowyToggle(pDevice, s_pFont, "Startup Chat Tip", showTip, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                ModuriWelcome::SetTipEnabled(!showTip, Config::GetIniPath().c_str());
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        if (curHudStyle == 1 || curHudStyle == 2)
        {
            const bool showStam = Config::ShowStamina();
            if (DrawSnowyToggle(pDevice, s_pFont, "Stamina Bar", showStam, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowStamina(!showStam);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        {
            const bool showFps = Config::ShowFPS();
            if (DrawSnowyToggle(pDevice, s_pFont, "FPS Counter", showFps, col2X, c2y, colW, btnH, mouseX, mouseY, uiDown, uiClicked))
            {
                Config::SetShowFPS(!showFps);
                ShowToast("Saved");
            }
            c2y += btnH + gap;
        }

        if (Config::ShowFPS())
        {
            const char* posNames[4] = {
                "FPS Corner: Top-Left", "FPS Corner: Top-Right",
                "FPS Corner: Bottom-Left", "FPS Corner: Bottom-Right"
            };
            const int curPos = std::clamp(Config::GetFpsPosition(), 0, 3);
            if (DrawSnowyDropdown(pDevice, s_pFont, posNames[curPos], col2X, c2y, colW, btnH, g_activeDropdown.id == 5, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 5) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 5;
                    g_activeDropdown.x = col2X;
                    g_activeDropdown.y = c2y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = curPos;
                    g_activeDropdown.items = { { posNames[0] }, { posNames[1] }, { posNames[2] }, { posNames[3] } };
                }
            }
            c2y += btnH + gap;

            const char* szNames[3] = { "FPS Size: Small (85%)", "FPS Size: Medium (100%)", "FPS Size: Large (125%)" };
            const int curSz = std::clamp(Config::GetFpsSize(), 0, 2);
            if (DrawSnowyDropdown(pDevice, s_pFont, szNames[curSz], col2X, c2y, colW, btnH, g_activeDropdown.id == 6, mouseX, mouseY, uiDown, uiClicked))
            {
                if (g_activeDropdown.id == 6) g_activeDropdown.id = 0;
                else
                {
                    g_activeDropdown.id = 6;
                    g_activeDropdown.x = col2X;
                    g_activeDropdown.y = c2y + btnH + 2.0f;
                    g_activeDropdown.w = colW;
                    g_activeDropdown.selectedIdx = curSz;
                    g_activeDropdown.items = { { szNames[0] }, { szNames[1] }, { szNames[2] } };
                }
            }
            c2y += btnH + gap;

            float curFpsX = Config::GetFpsOffsetX();
            if (DrawSnowySlider(pDevice, s_pFont, "FPS Pos X", col2X, c2y, colW, btnH, 0.0f, 300.0f, curFpsX, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 4))
                Config::SetFpsOffsetX(curFpsX, false);
            c2y += btnH + gap;

            float curFpsY = Config::GetFpsOffsetY();
            if (DrawSnowySlider(pDevice, s_pFont, "FPS Pos Y", col2X, c2y, colW, btnH, 0.0f, 200.0f, curFpsY, "%.0f px", mouseX, mouseY, uiDown, uiClicked, 5))
                Config::SetFpsOffsetY(curFpsY, false);
        }

        // 4. Bottom Action Row (Reset & Close side by side) + Footer
        const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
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
            s_pSmallFont->DrawTextA(nullptr, "Auto-saved to .ini | /hudmod  /modhud  /mods", -1, &rcMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        ModuriNav::DrawResizeGripAndTooltip(pDevice, s_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * g_uiScale, hoveredRailTipCy, g_uiScale);
    }
    // =========================================================================
    // FLOATING DROPDOWN POPUP (#ddlist: bg #050509, 1px #8b5cf6 border, sel #1b1b2b)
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
            if (di.hasSwatch)
            {
                DrawRoundedRect(pDevice, g_activeDropdown.x + 15.0f * g_uiScale, iy + (itemH - 16.0f * g_uiScale) * 0.5f, 16.0f * g_uiScale, 16.0f * g_uiScale, 2.0f * g_uiScale, (di.swatchColor & 0x00FFFFFF) | 0xFF000000);
                itemTxtX = g_activeDropdown.x + 39.0f * g_uiScale;
            }
            else if (di.modIconType >= 0)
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
                if (!s_opened)
                {
                    finishAndExit();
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

    // Toast notification (#toast: bottom 60px, centered, #15151f bg, 1px #8b5cf6 border, auto-sized)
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

    finishAndExit();
}
