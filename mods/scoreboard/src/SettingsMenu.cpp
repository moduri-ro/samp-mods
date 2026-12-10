#define _CRT_SECURE_NO_WARNINGS
#include "SettingsMenu.h"
#include "Config.h"
#include "SampUtils.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModuriNav.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
    constexpr DWORD COL_BG       = D3DCOLOR_ARGB(255, 11, 11, 18);   // #0B0B12
    constexpr DWORD COL_PANEL    = D3DCOLOR_ARGB(255, 14, 14, 22);   // #0E0E16
    constexpr DWORD COL_BTN      = D3DCOLOR_ARGB(255, 5, 5, 9);      // #050509
    constexpr DWORD COL_BTN_HOV  = D3DCOLOR_ARGB(255, 21, 21, 31);   // #15151F
    constexpr DWORD COL_BORDER   = D3DCOLOR_ARGB(255, 35, 35, 47);   // #23232F
    constexpr DWORD COL_LINE     = D3DCOLOR_ARGB(255, 35, 35, 43);   // #23232B
    constexpr DWORD COL_ROW_SEL  = D3DCOLOR_ARGB(255, 21, 21, 29);   // #15151D
    constexpr DWORD COL_TEXT     = D3DCOLOR_ARGB(255, 232, 232, 240);// #E8E8F0
    constexpr DWORD COL_TEXT2    = D3DCOLOR_ARGB(255, 197, 203, 218);// #C5CBDA
    constexpr DWORD COL_MUTED    = D3DCOLOR_ARGB(255, 154, 154, 176);// #9A9AB0
    constexpr DWORD COL_PURPLE   = D3DCOLOR_ARGB(255, 139, 92, 246); // #8B5CF6
    constexpr DWORD COL_PURPLE_H = D3DCOLOR_ARGB(255, 167, 139, 250);// #A78BFA
    constexpr DWORD COL_THUMB    = D3DCOLOR_ARGB(255, 59, 59, 94);   // #3B3B5E
    constexpr DWORD COL_THUMB_H  = D3DCOLOR_ARGB(255, 84, 84, 128);
    constexpr DWORD COL_RED      = D3DCOLOR_ARGB(255, 239, 68, 68);  // #EF4444

    bool        g_isOpen          = false;
    bool        g_wasLmbDown      = false;
    bool        g_wasEscDown      = false;
    bool        g_draggingWin     = false;
    bool        g_freezeOwned     = false;
    int         g_activeSlider    = -1;
    float       g_dragOffX        = 0.0f;
    float       g_dragOffY        = 0.0f;
    float       g_winX            = -1.0f;
    float       g_winY            = -1.0f;
    float       g_lastFontScale   = 0.0f;
    bool        g_fontRegistered  = false;

    std::string g_toastText;
    DWORD       g_toastUntil      = 0;

    ID3DXFont*        g_pTitleFont = nullptr;
    ID3DXFont*        g_pFont      = nullptr;
    ID3DXFont*        g_pSmallFont = nullptr;
    ID3DXFont*        g_pBadgeFont = nullptr;
    IDirect3DDevice9* g_fontDev    = nullptr;

    void ReleaseFonts()
    {
        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pFont)      { g_pFont->Release();      g_pFont      = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }
        if (g_pBadgeFont) { g_pBadgeFont->Release(); g_pBadgeFont = nullptr; }
        g_fontDev = nullptr;
        g_lastFontScale = 0.0f;
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (g_fontDev && g_fontDev != pDevice)
            ReleaseFonts();

        if (!g_fontRegistered)
            g_fontRegistered = ModuriFont::EnsureInterLoaded();

        if (g_pFont && fabsf(uiScale - g_lastFontScale) < 0.01f)
            return;

        ReleaseFonts();
        g_fontDev = pDevice;
        g_lastFontScale = uiScale;

        const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
        auto makeFont = [&](int px, UINT weight) -> ID3DXFont* {
            ID3DXFont* f = nullptr;
            D3DXCreateFontA(pDevice, (std::max)(11, static_cast<int>(px * uiScale + 0.5f)),
                0, weight, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, &f);
            if (!f)
            {
                D3DXCreateFontA(pDevice, (std::max)(11, static_cast<int>(px * uiScale + 0.5f)),
                    0, weight, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                    CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", &f);
            }
            return f;
        };
        g_pTitleFont = makeFont(24, FW_SEMIBOLD);
        g_pFont      = makeFont(21, FW_NORMAL);
        g_pSmallFont = makeFont(17, FW_NORMAL);
        g_pBadgeFont = makeFont(17, FW_NORMAL);
    }

    bool Hit(float mx, float my, float x, float y, float w, float h)
    {
        return mx >= x && mx <= x + w && my >= y && my <= y + h;
    }

    void DrawTextStr(ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD fmt, DWORD col)
    {
        if (!f || !txt) return;
        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        f->DrawTextA(nullptr, txt, -1, &rc, fmt, col);
    }

    void DrawVectorCursor(IDirect3DDevice9* pDevice, float x, float y, float s)
    {
        const float px = x, py = y;
        DrawUtils::Vertex2D fill[3] = {
            { px,              py,               0.0f, 1.0f, 0xFFFFFFFF },
            { px + 14.0f * s,  py + 10.0f * s,   0.0f, 1.0f, 0xFFFFFFFF },
            { px + 5.0f * s,   py + 14.5f * s,   0.0f, 1.0f, 0xFFFFFFFF }
        };
        DrawUtils::SetFlatStageState(pDevice);
        pDevice->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, fill, sizeof(DrawUtils::Vertex2D));
        DrawUtils::DrawThickLine(pDevice, px, py, px + 14.0f * s, py + 10.0f * s, 1.4f * s, 0xFF0A0A0E);
        DrawUtils::DrawThickLine(pDevice, px + 14.0f * s, py + 10.0f * s, px + 5.0f * s, py + 14.5f * s, 1.4f * s, 0xFF0A0A0E);
        DrawUtils::DrawThickLine(pDevice, px + 5.0f * s, py + 14.5f * s, px, py, 1.4f * s, 0xFF0A0A0E);
    }

    bool DrawToggleRow(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
        const char* label, bool val, float mx, float my, bool lmbClicked)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        const DWORD bg  = hov ? 0xFF15151F : 0xFF050509;
        const DWORD bor = hov ? 0xFF34364A : 0xFF23232F;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, 3.0f * uiScale, bg);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, 3.0f * uiScale, 1.0f * uiScale, bor);
        DrawTextStr(g_pFont, label, x + 12.0f * uiScale, y, w - 58.0f * uiScale, h,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hov ? 0xFFE8E8F0 : 0xFFC5CBDA);

        const float swW = 36.0f * uiScale;
        const float swH = 18.0f * uiScale;
        const float swX = x + w - swW - 12.0f * uiScale;
        const float swY = y + (h - swH) * 0.5f;
        DrawUtils::DrawRoundedRect(pDevice, swX, swY, swW, swH, swH * 0.5f, val ? 0xFF8B5CF6 : 0xFF1C1C28);
        DrawUtils::DrawRoundedBorder(pDevice, swX, swY, swW, swH, swH * 0.5f, 1.0f * uiScale, val ? 0xFFA78BFA : 0xFF2F2F42);
        const float knobD = swH - 4.0f * uiScale;
        const float knobX = val ? (swX + swW - knobD - 2.0f * uiScale) : (swX + 2.0f * uiScale);
        DrawUtils::DrawRoundedRect(pDevice, knobX, swY + 2.0f * uiScale, knobD, knobD, knobD * 0.5f, 0xFFE8E8F0);
        return hov && lmbClicked;
    }

    bool DrawCycleRow(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
        const char* label, const char* valueTxt, float mx, float my, bool lmbClicked)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        const DWORD bg  = hov ? 0xFF15151F : 0xFF050509;
        const DWORD bor = hov ? 0xFF34364A : 0xFF23232F;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, 3.0f * uiScale, bg);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, 3.0f * uiScale, 1.0f * uiScale, bor);
        DrawTextStr(g_pFont, label, x + 12.0f * uiScale, y, 120.0f * uiScale, h,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hov ? 0xFFE8E8F0 : 0xFFC5CBDA);
        DrawTextStr(g_pSmallFont, valueTxt, x + 120.0f * uiScale, y, w - 132.0f * uiScale, h,
            DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFA78BFA);
        return hov && lmbClicked;
    }

    bool DrawSliderRow(IDirect3DDevice9* pDevice, int sliderId, float x, float y, float w, float h, float uiScale,
        const char* label, float normVal, const char* valTxt, float mx, float my, bool lmbDown, bool lmbClicked, float& outNorm)
    {
        const float labelW = 120.0f * uiScale;
        const float trkX = x + labelW;
        const float trkW = (std::max)(40.0f * uiScale, w - labelW);
        const bool hov = Hit(mx, my, trkX, y, trkW, h);

        if (lmbClicked && hov) g_activeSlider = sliderId;

        bool changed = false;
        if (g_activeSlider == sliderId && lmbDown)
        {
            outNorm = (std::clamp)((mx - trkX) / trkW, 0.0f, 1.0f);
            changed = true;
        }
        else
        {
            outNorm = (std::clamp)(normVal, 0.0f, 1.0f);
        }

        DrawTextStr(g_pFont, label, x + 2.0f * uiScale, y, labelW - 8.0f * uiScale, h,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFC5CBDA);

        const bool active = (g_activeSlider == sliderId);
        DrawUtils::DrawRoundedRect(pDevice, trkX, y, trkW, h, 3.0f * uiScale, 0xFF050509);
        DrawUtils::DrawRoundedBorder(pDevice, trkX, y, trkW, h, 3.0f * uiScale, 1.0f * uiScale, (hov || active) ? 0xFF8B5CF6 : 0xFF23232F);

        const float fillW = trkW * outNorm;
        if (fillW > 2.0f)
            DrawUtils::DrawRoundedRect(pDevice, trkX + 1.0f, y + 1.0f, fillW - 2.0f, h - 2.0f, 2.0f * uiScale, 0x458B5CF6);

        const float thumbW = 34.0f * uiScale;
        const float thumbX = trkX + outNorm * (trkW - thumbW);
        DrawUtils::DrawRoundedRect(pDevice, thumbX, y + 2.0f * uiScale, thumbW, h - 4.0f * uiScale, 2.0f * uiScale, active ? 0xFF8B5CF6 : 0xFF3B3B5E);
        DrawTextStr(g_pSmallFont, valTxt, trkX, y, trkW, h,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFE8E8F0);
        return changed;
    }

    bool DrawActionBtn(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
        const char* label, DWORD hovBorderCol, float mx, float my, bool lmbClicked)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        const bool danger = (hovBorderCol == COL_RED);
        const DWORD bg  = hov ? (danger ? 0xFF281318 : 0xFF15151F) : 0xFF050509;
        const DWORD bor = hov ? hovBorderCol : 0xFF23232F;
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, 3.0f * uiScale, bg);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, 3.0f * uiScale, 1.0f * uiScale, bor);
        DrawTextStr(g_pFont, label, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
            hov ? (danger ? 0xFFFCA5A5 : 0xFFE8E8F0) : 0xFFC5CBDA);
        return hov && lmbClicked;
    }
}

namespace SettingsMenu
{
    void Open(float x, float y)
    {
        ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
        g_isOpen = true;
        g_wasLmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        g_wasEscDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (x >= 0.0f && y >= 0.0f) { g_winX = x; g_winY = y; }
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;
    }

    void Close()
    {
        if (!g_isOpen) return;
        g_isOpen = false;
        g_draggingWin = false;
        g_activeSlider = -1;
        if (g_freezeOwned)
        {
            SampUtils::FreezeGameControls(false);
            g_freezeOwned = false;
        }
        SampUtils::ToggleCursor(false);
    }

    bool IsOpen() { return g_isOpen; }

    void Toggle()
    {
        if (g_isOpen) Close();
        else Open(-1.0f, -1.0f);
    }

    void ShowToast(const std::string& text, DWORD durationMs)
    {
        g_toastText = text;
        g_toastUntil = GetTickCount() + durationMs;
    }

    void OnLostDevice()
    {
        ReleaseFonts();
    }

    void OnResetDevice()
    {
    }

    void RenderToastOnly(IDirect3DDevice9* pDevice)
    {
        if (!pDevice || g_toastText.empty() || GetTickCount() > g_toastUntil)
            return;

        D3DVIEWPORT9 vp{};
        if (FAILED(pDevice->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;
        const float uiScale = (std::clamp)(static_cast<float>(vp.Height) / 1080.0f, 0.72f, 1.35f);
        EnsureFonts(pDevice, uiScale);
        if (!g_pSmallFont) return;

        RECT rcCalc = { 0, 0, 0, 0 };
        g_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float toastW = (std::max)(120.0f * uiScale, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (static_cast<float>(vp.Width) - toastW) * 0.5f;
        const float toastY = static_cast<float>(vp.Height) - 60.0f * uiScale;

        DrawUtils::Setup2DRenderState(pDevice);
        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_HOV);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_PURPLE);
        DrawTextStr(g_pSmallFont, g_toastText.c_str(), toastX, toastY, toastW, toastH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
    }

    void Render(IDirect3DDevice9* pDevice)
    {
        if (!g_isOpen || !pDevice)
            return;

        D3DVIEWPORT9 vp{};
        if (FAILED(pDevice->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;

        const float screenW = static_cast<float>(vp.Width);
        const float screenH = static_cast<float>(vp.Height);
        const float uiScale = (std::clamp)(screenH / 1080.0f, 0.65f, 3.5f);
        EnsureFonts(pDevice, uiScale);

        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;

        POINT pt{};
        GetCursorPos(&pt);
        HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
        if (hGameWnd) ScreenToClient(hGameWnd, &pt);
        const float mx = static_cast<float>(pt.x);
        const float my = static_cast<float>(pt.y);

        const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool lmbClicked = lmbDown && !g_wasLmbDown;
        const bool lmbReleased = !lmbDown && g_wasLmbDown;
        g_wasLmbDown = lmbDown;
        if (!lmbDown) { g_draggingWin = false; g_activeSlider = -1; }

        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        const bool escPressed = escDown && !g_wasEscDown;
        g_wasEscDown = escDown;
        if (escPressed)
        {
            Close();
            return;
        }

        static int   s_resizingEdge = 0;
        static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
        bool  railCollapsed = ModuriNav::IsRailCollapsed();
        float colFactor     = ModuriNav::GetColWidthFactor();
        const float padX     = 14.0f * uiScale;
        const float splitGap = 14.0f * uiScale;
        const float colGap   = 12.0f * uiScale;
        const float baseColW = 314.0f;
        float railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
        float colW  = baseColW * colFactor * uiScale;
        float rightAreaOffX = padX + railW + splitGap * 2.0f;
        float rightAreaW    = colW * 2.0f + colGap;
        float winW          = rightAreaOffX + rightAreaW + padX;
        const float btnH    = 42.0f * uiScale;
        const float gap     = 9.0f * uiScale;
        const float titleH  = 48.0f * uiScale;

        const int maxRows = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Count, 6);
        const float winH  = titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

        if (g_winX < 0.0f || g_winY < 0.0f || g_winX > screenW - 80.0f || g_winY > screenH - 80.0f)
        {
            g_winX = (screenW - winW) * 0.5f;
            g_winY = (screenH - winH) * 0.5f;
        }

        bool resizeHover = false;
        ModuriNav::UpdateWindowResize(
            mx, my, lmbClicked, lmbDown, lmbReleased, false,
            padX, splitGap, colGap, baseColW, titleH, uiScale,
            g_winX, g_winY, winW, winH,
            railCollapsed, colFactor,
            s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
            resizeHover);
        if (s_resizingEdge != 0)
        {
            railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
            colW  = baseColW * colFactor * uiScale;
            rightAreaOffX = padX + railW + splitGap * 2.0f;
            rightAreaW    = colW * 2.0f + colGap;
            winW          = rightAreaOffX + rightAreaW + padX;
        }

        const float closeAreaW = 42.0f * uiScale;
        const bool inTitleBar = (mx >= g_winX && mx <= g_winX + winW - closeAreaW &&
                                 my >= g_winY && my <= g_winY + titleH);
        if (lmbClicked && inTitleBar && s_resizingEdge == 0)
        {
            g_draggingWin = true;
            g_dragOffX = mx - g_winX;
            g_dragOffY = my - g_winY;
        }
        if (g_draggingWin && lmbDown)
        {
            g_winX = mx - g_dragOffX;
            g_winY = my - g_dragOffY;
        }
        g_winX = (std::clamp)(g_winX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
        g_winY = (std::clamp)(g_winY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

        const bool uiClicked = lmbClicked && !g_draggingWin && (s_resizingEdge == 0);
        const bool uiDown    = lmbDown && !g_draggingWin && (s_resizingEdge == 0);

        DrawUtils::Setup2DRenderState(pDevice);

        // Window frame (MODURI.RO Dark OLED — matches DamageInformer / CardHUD / ModManager)
        DrawUtils::DrawRoundedRect(pDevice, g_winX + 4.0f * uiScale, g_winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, D3DCOLOR_ARGB(120, 0, 0, 0));
        DrawUtils::DrawRoundedRect(pDevice, g_winX, g_winY, winW, winH, 6.0f * uiScale, COL_BG);
        DrawUtils::DrawRoundedBorder(pDevice, g_winX, g_winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);
        DrawUtils::DrawFilledBox(pDevice, g_winX + 4.0f * uiScale, g_winY, winW - 8.0f * uiScale, 2.0f * uiScale, COL_PURPLE);

        DrawTextStr(g_pTitleFont, "Settings - Scoreboard (TAB)", g_winX + 16.0f * uiScale, g_winY, winW - closeAreaW - 20.0f * uiScale, titleH,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float closeAreaX = g_winX + winW - closeAreaW;
        const bool closeHov = Hit(mx, my, closeAreaX, g_winY, closeAreaW, titleH);
        DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, g_winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && uiClicked)
        {
            Close();
            return;
        }

        DrawUtils::DrawFilledBox(pDevice, g_winX + 1.0f, g_winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
        const float sepX = g_winX + padX + railW + splitGap;
        DrawUtils::DrawFilledBox(pDevice, sepX, g_winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

        const float secLabelY = g_winY + titleH + 8.0f * uiScale;
        const float rowsTopY  = secLabelY + 22.0f * uiScale;
        const float rx        = g_winX + padX;
        const float col1X     = g_winX + rightAreaOffX;
        const float col2X     = col1X + colW + colGap;

        bool railToggled = false, railBtnHovered = false;
        ModuriNav::DrawRailHeader(pDevice, g_pSmallFont, rx, secLabelY, railW, railCollapsed, mx, my, uiClicked, uiScale, railToggled, railBtnHovered);

        DrawTextStr(g_pSmallFont, "GENERAL", col1X + 2.0f * uiScale, secLabelY, colW, 18.0f * uiScale, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        DrawTextStr(g_pSmallFont, "APPEARANCE", col2X + 2.0f * uiScale, secLabelY, colW, 18.0f * uiScale, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);

        const char* hoveredTip = (!g_draggingWin && s_resizingEdge == 0 && railBtnHovered)
            ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
            : nullptr;
        float hoveredTipCy = secLabelY + 9.0f * uiScale;

        if (ModuriNav::DrawLeftRail(pDevice, g_pFont, g_pSmallFont, ModuriNav::ModuriTab::Count,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mx, my, uiDown, uiClicked, uiScale,
            [](IDirect3DDevice9* d, int iconId, float cx, float cy, DWORD col) {
                if (iconId == 0)       MenuIcons::DrawIconHUD(d, cx, cy, col);
                else if (iconId == 1)  MenuIcons::DrawIconGauge(d, cx, cy, col);
                else if (iconId == 2)  MenuIcons::DrawIconMap(d, cx, cy, col);
                else if (iconId == 3)  MenuIcons::DrawIconCrosshair(d, cx, cy, col);
                else if (iconId == 4)  MenuIcons::DrawIconRadar(d, cx, cy, col);
                else if (iconId == 5)  MenuIcons::DrawIconDialogs(d, cx, cy, col);
                else if (iconId == 6)  MenuIcons::DrawIconGrass(d, cx, cy, col);
                else if (iconId == 7)  MenuIcons::DrawIconFixes(d, cx, cy, col);
                else if (iconId == 8)  MenuIcons::DrawIconModManager(d, cx, cy, col);
                else if (iconId == 9)  MenuIcons::DrawIconNeon(d, cx, cy, col);
                else if (iconId == 10) MenuIcons::DrawIconBorderless(d, cx, cy, col);
            },
            []() { SettingsMenu::Close(); }, g_winX, g_winY, hoveredTip, hoveredTipCy))
        {
            return;
        }

        // Right 2-column settings grid
        bool dirty = false;
        auto& cfg = ScoreboardCfg::g_cfg;

        // Col 1
        if (DrawToggleRow(pDevice, col1X, rowsTopY + 0 * (btnH + gap), colW, btnH, uiScale, "Modern TAB", cfg.enabled, mx, my, uiClicked))
        { cfg.enabled = !cfg.enabled; dirty = true; }

        if (DrawToggleRow(pDevice, col1X, rowsTopY + 1 * (btnH + gap), colW, btnH, uiScale, "Show FPS", cfg.showFps, mx, my, uiClicked))
        { cfg.showFps = !cfg.showFps; dirty = true; }

        static const char* kSortLabels[] = { "ID", "Score" };
        if (DrawCycleRow(pDevice, col1X, rowsTopY + 2 * (btnH + gap), colW, btnH, uiScale, "Sort Order", kSortLabels[cfg.sort % 2], mx, my, uiClicked))
        { cfg.sort = (cfg.sort + 1) % 2; dirty = true; }

        static const char* kColorLabels[] = { "Dot", "Text", "None" };
        if (DrawCycleRow(pDevice, col1X, rowsTopY + 3 * (btnH + gap), colW, btnH, uiScale, "Player Color", kColorLabels[cfg.playerColor % 3], mx, my, uiClicked))
        { cfg.playerColor = (cfg.playerColor + 1) % 3; dirty = true; }

        // Col 2
        char rowsTxt[32];
        std::snprintf(rowsTxt, sizeof(rowsTxt), "%d", cfg.maxRows);
        float rowsNorm = static_cast<float>(cfg.maxRows - 8) / 14.0f;
        if (DrawSliderRow(pDevice, 0, col2X, rowsTopY + 0 * (btnH + gap), colW, btnH, uiScale, "Visible Rows", rowsNorm, rowsTxt, mx, my, uiDown, uiClicked, rowsNorm))
        { cfg.maxRows = 8 + static_cast<int>(rowsNorm * 14.0f + 0.5f); dirty = true; }

        char scaleTxt[32];
        std::snprintf(scaleTxt, sizeof(scaleTxt), "%d%%", static_cast<int>(cfg.scale * 100.0f + 0.5f));
        float scaleNorm = (cfg.scale - 0.75f) / 0.65f;
        if (DrawSliderRow(pDevice, 1, col2X, rowsTopY + 1 * (btnH + gap), colW, btnH, uiScale, "TAB Scale", scaleNorm, scaleTxt, mx, my, uiDown, uiClicked, scaleNorm))
        { cfg.scale = 0.75f + scaleNorm * 0.65f; dirty = true; }

        char opTxt[32];
        std::snprintf(opTxt, sizeof(opTxt), "%d%%", static_cast<int>(cfg.opacity * 100.0f + 0.5f));
        float opNorm = (cfg.opacity - 0.50f) / 0.50f;
        if (DrawSliderRow(pDevice, 2, col2X, rowsTopY + 2 * (btnH + gap), colW, btnH, uiScale, "Opacity", opNorm, opTxt, mx, my, uiDown, uiClicked, opNorm))
        { cfg.opacity = 0.50f + opNorm * 0.50f; dirty = true; }

        if (dirty)
        {
            ScoreboardCfg::Save();
            ShowToast("Saved", 1000);
        }

        // Bottom action row
        const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
        if (DrawActionBtn(pDevice, col1X, actionY, colW, btnH, uiScale, "Reset to Defaults", COL_RED, mx, my, uiClicked))
        {
            ScoreboardCfg::ResetDefaults();
            ScoreboardCfg::Save();
            ShowToast("Reset!", 1000);
        }
        if (DrawActionBtn(pDevice, col2X, actionY, colW, btnH, uiScale, "Close", COL_PURPLE, mx, my, uiClicked))
        {
            Close();
            return;
        }

        // Footer hint
        const float footY = g_winY + winH - 28.0f * uiScale;
        DrawTextStr(g_pSmallFont, "Auto-saved to .ini | /modtab  /mods", col1X, footY, winW - railW - padX * 2.0f, 20.0f * uiScale,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        DrawVectorCursor(pDevice, mx, my, uiScale);
    }
}
