#include "SettingsMenu.h"
#include "AutoLoginEngine.h"
#include "DrawUtils.h"
#include "ModuriNav.h"
#include "SampUtils.h"
#include "Vault.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    constexpr DWORD COL_TEXT     = D3DCOLOR_ARGB(255, 249, 248, 250);
    constexpr DWORD COL_TEXT2    = D3DCOLOR_ARGB(255, 197, 203, 218);
    constexpr DWORD COL_MUTED    = D3DCOLOR_ARGB(255, 154, 154, 176);
    constexpr DWORD COL_ACCENT   = D3DCOLOR_ARGB(255, 255, 80, 94);   // #FF505E
    constexpr DWORD COL_ACCENT_H = D3DCOLOR_ARGB(255, 255, 120, 130);
    constexpr DWORD COL_BORDER   = D3DCOLOR_ARGB(255, 35, 35, 47);
    constexpr DWORD COL_INPUT_BG = D3DCOLOR_ARGB(235, 18, 20, 28);
    constexpr DWORD COL_PILL_BG  = D3DCOLOR_ARGB(242, 16, 17, 25);
    constexpr DWORD COL_GREEN    = D3DCOLOR_ARGB(255, 34, 197, 94);
    constexpr DWORD COL_AMBER    = D3DCOLOR_ARGB(255, 245, 158, 11);
    constexpr DWORD COL_RED      = D3DCOLOR_ARGB(255, 239, 68, 68);

    bool  g_isOpen         = false;
    bool  g_wasLmbDown     = false;
    bool  g_wasEscDown     = false;
    bool  g_freezeOwned    = false;
    int   g_activeSlider   = -1;
    float g_lastFontScale  = 0.0f;
    bool  g_fontRegistered = false;

    // Accounts tab state
    std::string g_passInput;
    bool        g_passFocused     = false;
    bool        g_showPassPlain   = false;
    float       g_accountsScrollY = 0.0f;
    std::string g_confirmDelSrv;
    std::string g_confirmDelNick;
    DWORD       g_confirmDelUntil = 0;

    // Toast state
    std::string g_toastText;
    DWORD       g_toastUntil = 0;

    // D3D9 resources (all released in OnLostDevice)
    ID3DXFont*             g_pTitleFont = nullptr;
    ID3DXFont*             g_pFont      = nullptr;
    ID3DXFont*             g_pSmallFont = nullptr;
    IDirect3DDevice9*      g_fontDev    = nullptr;
    IDirect3DStateBlock9*  g_stateBlock = nullptr;
    IDirect3DDevice9*      g_sbDev      = nullptr;

    void ReleaseResources()
    {
        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pFont)      { g_pFont->Release();      g_pFont      = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }
        if (g_stateBlock) { g_stateBlock->Release(); g_stateBlock = nullptr; }
        g_fontDev = nullptr;
        g_sbDev = nullptr;
        g_lastFontScale = 0.0f;
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (g_fontDev && g_fontDev != pDevice)
            ReleaseResources();

        if (!g_fontRegistered)
            g_fontRegistered = ModuriFont::EnsureInterLoaded();

        if (g_pFont && fabsf(uiScale - g_lastFontScale) < 0.01f)
            return;

        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pFont)      { g_pFont->Release();      g_pFont      = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }

        g_fontDev = pDevice;
        g_lastFontScale = uiScale;

        const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
        auto makeFont = [&](float px, UINT weight) -> ID3DXFont* {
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

        g_pTitleFont = makeFont(ModuriNav::HeadingFont, FW_SEMIBOLD);
        g_pFont      = makeFont(ModuriNav::MainFont, FW_NORMAL);
        g_pSmallFont = makeFont(ModuriNav::CaptionFont, FW_NORMAL);
    }

    void EnsureStateBlock(IDirect3DDevice9* pDevice)
    {
        if (g_stateBlock && g_sbDev == pDevice)
            return;
        if (g_stateBlock) { g_stateBlock->Release(); g_stateBlock = nullptr; }
        g_sbDev = pDevice;
        pDevice->CreateStateBlock(D3DSBT_ALL, &g_stateBlock);
    }

    bool Hit(float mx, float my, float x, float y, float w, float h)
    {
        return mx >= x && mx <= x + w && my >= y && my <= y + h;
    }

    void DrawTextStr(ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD fmt, DWORD col)
    {
        if (!f || !txt) return;
        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        ModuriNav::Text(f, nullptr, txt, -1, &rc, fmt, col);
    }

    void DrawTextRaw(ID3DXFont* f, const char* txt, float x, float y, float w, float h, DWORD fmt, DWORD col)
    {
        if (!f || !txt) return;
        RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
        ModuriNav::Text(f, nullptr, txt, static_cast<int>(strlen(txt)), &rc, fmt, col);
    }

    float MeasureTextRaw(ID3DXFont* f, const char* txt)
    {
        if (!f || !txt || !txt[0]) return 0.0f;
        RECT rc = { 0, 0, 0, 0 };
        ModuriNav::Text(f, nullptr, txt, static_cast<int>(strlen(txt)), &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        return static_cast<float>(rc.right - rc.left);
    }

    std::string TrimToWidth(ID3DXFont* f, const std::string& s, float maxW)
    {
        if (!f || s.empty() || maxW <= 8.0f) return s;
        if (MeasureTextRaw(f, s.c_str()) <= maxW) return s;
        const float ellW = MeasureTextRaw(f, "...");
        std::string cur = s;
        while (!cur.empty() && MeasureTextRaw(f, cur.c_str()) + ellW > maxW)
            cur.pop_back();
        return cur + "...";
    }

    bool DrawActionBtn(IDirect3DDevice9* pDevice, float x, float y, float w, float h,
                       const char* label, DWORD hovBorderCol, float mx, float my, bool lmbClicked)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        const bool danger = (hovBorderCol == COL_RED);
        ModuriNav::SettingsRows::line(pDevice, x, y, w, h, hov);
        DrawTextStr(g_pFont, label, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
            hov ? (danger ? 0xFFFCA5A5 : COL_TEXT) : COL_TEXT2);
        return hov && lmbClicked;
    }

    bool DrawPillBtn(IDirect3DDevice9* pDevice, float x, float y, float w, float h, float uiScale,
                     const char* label, DWORD fillCol, DWORD hovFillCol, DWORD textCol,
                     float mx, float my, bool lmbClicked, bool translate = true,
                     DWORD borderCol = 0, DWORD hovBorderCol = 0, DWORD hovTextCol = 0)
    {
        const bool hov = Hit(mx, my, x, y, w, h);
        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, 4.5f * uiScale, hov ? hovFillCol : fillCol);
        const DWORD bCol = hov ? (hovBorderCol ? hovBorderCol : borderCol) : borderCol;
        if (bCol != 0)
            DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, 4.5f * uiScale, 1.0f * uiScale, bCol);
        const DWORD tCol = (hov && hovTextCol != 0) ? hovTextCol : textCol;
        if (translate)
            DrawTextStr(g_pSmallFont, label, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, tCol);
        else
            DrawTextRaw(g_pSmallFont, label, x, y, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, tCol);
        return hov && lmbClicked;
    }

    std::string ReadClipboardAscii()
    {
        std::string out;
        if (!OpenClipboard(nullptr)) return out;
        HANDLE hData = GetClipboardData(CF_TEXT);
        if (hData)
        {
            if (const char* p = static_cast<const char*>(GlobalLock(hData)))
            {
                for (; *p && out.size() < 128; ++p)
                {
                    unsigned char c = static_cast<unsigned char>(*p);
                    if (c >= 0x20 && c <= 0x7E) out.push_back(static_cast<char>(c));
                }
                GlobalUnlock(hData);
            }
        }
        CloseClipboard();
        return out;
    }

    void ClearPassInput()
    {
        if (!g_passInput.empty())
            SecureZeroMemory(g_passInput.data(), g_passInput.size());
        g_passInput.clear();
        g_passFocused = false;
        g_showPassPlain = false;
    }

    void SavePasswordFromEditor()
    {
        ServerSessionInfo session = AutoLoginEngine::GetSession();
        if (!session.valid())
        {
            SettingsMenu::ShowToast("Connect to a server first", 1400);
            return;
        }
        if (g_passInput.empty())
        {
            SettingsMenu::ShowToast("Enter a password first", 1400);
            return;
        }
        const bool ok = Vault::SaveAccountPlain(
            session.serverKey, session.displayName, session.ipPort,
            session.nickname, g_passInput, true);
        ClearPassInput();
        AutoLoginEngine::ClearWrongPasswordPause();
        if (ok)
            SettingsMenu::ShowToast("Saved", 1200);
        else
            SettingsMenu::ShowToast("Save failed", 1400);
    }

    void RenderToast(IDirect3DDevice9* pDevice, const D3DVIEWPORT9& vp)
    {
        if (g_toastText.empty() || GetTickCount() > g_toastUntil)
            return;

        const float uiScale = (std::clamp)(static_cast<float>(vp.Height) / 1080.0f, 0.72f, 1.35f);
        EnsureFonts(pDevice, uiScale);
        if (!g_pSmallFont) return;

        RECT rcCalc = { 0, 0, 0, 0 };
        ModuriNav::Text(g_pSmallFont, nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float toastW = (std::max)(120.0f * uiScale, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (static_cast<float>(vp.Width) - toastW) * 0.5f;
        const float toastY = static_cast<float>(vp.Height) - 60.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_PILL_BG);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_ACCENT);
        DrawTextStr(g_pSmallFont, g_toastText.c_str(), toastX, toastY, toastW, toastH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
    }

    void RenderSaveBar(IDirect3DDevice9* pDevice, const D3DVIEWPORT9& vp)
    {
        if (g_isOpen || !AutoLoginEngine::HasPendingPrompt())
            return;

        const float uiScale = (std::clamp)(static_cast<float>(vp.Height) / 1080.0f, 0.72f, 1.35f);
        EnsureFonts(pDevice, uiScale);
        if (!g_pFont || !g_pSmallFont) return;

        const PendingCaptureInfo& cap = AutoLoginEngine::GetPendingCapture();
        const bool ro = ModuriNav::Romanian();

        char title[160];
        if (cap.isUpdate)
            std::snprintf(title, sizeof(title), ro ? "Actualizezi parola pentru %s?" : "Update saved password for %s?", cap.session.nickname.c_str());
        else
            std::snprintf(title, sizeof(title), ro ? "Salvezi parola pentru %s?" : "Save password for %s?", cap.session.nickname.c_str());

        const char* btnSave  = ro ? "Ctrl+S Salveaza" : "Ctrl+S Save";
        const char* btnNever = ro ? "Ctrl+N Niciodata" : "Ctrl+N Never";

        const float titleW = MeasureTextRaw(g_pFont, title);
        const float saveW  = MeasureTextRaw(g_pSmallFont, btnSave) + 22.0f * uiScale;
        const float neverW = MeasureTextRaw(g_pSmallFont, btnNever) + 22.0f * uiScale;
        const float padX   = 16.0f * uiScale;
        const float gap    = 10.0f * uiScale;
        const float barW   = padX * 2.0f + titleW + gap * 2.0f + saveW + neverW;
        const float barH   = 44.0f * uiScale;
        const float barX   = (static_cast<float>(vp.Width) - barW) * 0.5f;
        const float barY   = static_cast<float>(vp.Height) - 108.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, barX, barY, barW, barH, 6.0f * uiScale, COL_PILL_BG);
        DrawUtils::DrawRoundedBorder(pDevice, barX, barY, barW, barH, 6.0f * uiScale, 1.2f * uiScale, COL_ACCENT);

        DrawTextRaw(g_pFont, title, barX + padX, barY, titleW + 8.0f * uiScale, barH,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float btnH = 28.0f * uiScale;
        const float btnY = barY + (barH - btnH) * 0.5f;
        const float saveX = barX + padX + titleW + gap;
        const float neverX = saveX + saveW + gap;

        DrawUtils::DrawRoundedRect(pDevice, saveX, btnY, saveW, btnH, 4.0f * uiScale, COL_ACCENT);
        DrawTextRaw(g_pSmallFont, btnSave, saveX, btnY, saveW, btnH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, 0xFFFFFFFF);

        DrawUtils::DrawRoundedRect(pDevice, neverX, btnY, neverW, btnH, 4.0f * uiScale, 0xFF232531);
        DrawTextRaw(g_pSmallFont, btnNever, neverX, btnY, neverW, btnH,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);
    }

    void RenderMenu(IDirect3DDevice9* pDevice, const D3DVIEWPORT9& vp)
    {
        const float screenW = static_cast<float>(vp.Width);
        const float screenH = static_cast<float>(vp.Height);
        const float uiScale = ModuriNav::Scale(screenW, screenH);
        EnsureFonts(pDevice, uiScale);
        if (!g_pFont || !g_pSmallFont || !g_pTitleFont)
            return;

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
        g_wasLmbDown = lmbDown;
        if (!lmbDown) g_activeSlider = -1;

        const bool escDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        const bool escPressed = escDown && !g_wasEscDown;
        g_wasEscDown = escDown;
        if (escPressed)
        {
            if (g_passFocused)
                g_passFocused = false;
            else
            {
                SettingsMenu::Close();
                return;
            }
        }

        const float padX     = 14.0f * uiScale;
        const float splitGap = 14.0f * uiScale;
        const float colGap   = 12.0f * uiScale;
        const float railW    = ModuriNav::RailWidth * uiScale;
        const float colW     = 314.0f * ModuriNav::GetColWidthFactor() * uiScale;
        const float rightOff = padX + railW + splitGap * 2.0f;
        const float pageW    = colW * 2.0f + colGap;
        const float winW     = rightOff + pageW + padX;
        const float btnH     = 50.0f * uiScale;
        const float gap      = 12.0f * uiScale;
        const float titleH   = 48.0f * uiScale;
        const int   maxRows  = ModuriNav::GetCompactRailRows(ModuriNav::ModuriTab::Count, 7);
        const float winH     = 22.0f * uiScale + titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;
        const float winX     = 0.0f;
        const float winY     = (std::max)(0.0f, (std::min)(38.0f * uiScale, screenH - winH));

        // 1. Fading full-screen backdrop
        ModuriNav::Background(pDevice, winW, uiScale);

        // 2. Title & close X
        const float closeAreaW = 42.0f * uiScale;
        DrawTextStr(g_pTitleFont, "Settings - AutoLogin", winX + rightOff, winY, pageW - closeAreaW, titleH,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

        const float closeAreaX = winX + winW - closeAreaW;
        const bool closeHov = Hit(mx, my, closeAreaX, winY, closeAreaW, titleH);
        DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, winY + titleH * 0.5f,
            6.0f * uiScale, 1.8f * uiScale, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && lmbClicked)
        {
            SettingsMenu::Close();
            return;
        }

        // 3. Shared left sidebar
        if (ModuriNav::Sidebar(pDevice, g_pFont, g_pSmallFont, ModuriNav::ModuriTab::Count,
            mx, my, lmbClicked, uiScale, []() { SettingsMenu::Close(); }, false, 0.0f))
        {
            return;
        }

        const float col1X = winX + rightOff;
        const float col2X = col1X + colW + colGap;

        // 4. Tabs: Settings | Accounts
        const float tabsY = winY + titleH + 4.0f * uiScale;
        ModuriNav::SettingsRows::pageCaption = g_pSmallFont;
        ModuriNav::SettingsRows::scale = uiScale;
        const bool onAccountsTab = ModuriNav::SettingsRows::tabs(
            pDevice, g_pFont, col1X, tabsY, pageW, "Settings", "Accounts", mx, my, lmbClicked, uiScale);

        const float rowsTopY = tabsY + 48.0f * uiScale;
        const float baseActionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);
        float actionY = baseActionY;
        const ServerSessionInfo session = AutoLoginEngine::GetSession();
        const bool ro = ModuriNav::Romanian();

        if (!onAccountsTab)
        {
            g_passFocused = false;
            auto& cfg = Vault::Settings();
            bool dirty = false;

            SavedAccount* curAcc = session.valid()
                ? Vault::FindAccount(session.serverKey, session.ipPort, session.nickname)
                : nullptr;

            // Current Session Card (visually distinct from the settings toggles below; click to open Accounts)
            const float cardH = 58.0f * uiScale;
            const bool overSessionCard = Hit(mx, my, col1X, rowsTopY, pageW, cardH);
            DrawUtils::DrawRoundedRect(pDevice, col1X, rowsTopY, pageW, cardH, 6.0f * uiScale,
                overSessionCard ? 0xE6181B29 : 0xD8131520);
            DrawUtils::DrawRoundedBorder(pDevice, col1X, rowsTopY, pageW, cardH, 6.0f * uiScale, 1.0f * uiScale,
                overSessionCard ? 0x44FF505E : 0x24FFFFFF);
            DrawUtils::DrawFilledBox(pDevice, col1X, rowsTopY + 10.0f * uiScale, 3.0f * uiScale, cardH - 20.0f * uiScale, COL_ACCENT);
            if (overSessionCard && lmbClicked)
                ModuriNav::SettingsRows::second = true;

            const char* badgeTxt = "Not saved";
            DWORD badgeFill = 0xFF252836;
            DWORD badgeTextCol = COL_MUTED;
            DWORD dotCol = COL_MUTED;
            if (AutoLoginEngine::IsWrongPasswordPaused())
            {
                badgeTxt = "Paused";
                badgeFill = 0x33F59E0B;
                badgeTextCol = COL_AMBER;
                dotCol = COL_AMBER;
            }
            else if (curAcc && !curAcc->dpapiHex.empty())
            {
                badgeTxt = curAcc->enabled ? "Saved (ON)" : "Saved (OFF)";
                badgeFill = curAcc->enabled ? 0x2A22C55E : 0x33F59E0B;
                badgeTextCol = curAcc->enabled ? COL_GREEN : COL_AMBER;
                dotCol = curAcc->enabled ? COL_GREEN : COL_AMBER;
            }

            // Status pill on the right of the session card
            const float pillW = 112.0f * uiScale;
            const float pillH = 26.0f * uiScale;
            const float pillX = col1X + pageW - pillW - 14.0f * uiScale;
            const float pillY = rowsTopY + (cardH - pillH) * 0.5f;
            DrawUtils::DrawRoundedRect(pDevice, pillX, pillY, pillW, pillH, 13.0f * uiScale, badgeFill);
            DrawTextStr(g_pSmallFont, badgeTxt, pillX, pillY, pillW, pillH,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, badgeTextCol);

            // Session account + server text
            const float textX = col1X + 18.0f * uiScale;
            const float textMaxW = pillX - textX - 12.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, textX, rowsTopY + 18.0f * uiScale, 8.0f * uiScale, 8.0f * uiScale, 4.0f * uiScale, dotCol);
            const std::string topLine = session.valid()
                ? session.nickname
                : (ro ? "Neconectat la server" : "Not connected");
            const std::string subLine = session.valid()
                ? ((session.serverKey.rfind(session.displayName, 0) == 0) ? session.displayName : (session.displayName + "  |  " + session.serverKey))
                : (ro ? "Intra pe un server SA-MP pentru detectare automata" : "Join a SA-MP server for automatic detection");
            DrawTextRaw(g_pFont, TrimToWidth(g_pFont, topLine, textMaxW - 16.0f * uiScale).c_str(),
                textX + 14.0f * uiScale, rowsTopY + 8.0f * uiScale, textMaxW - 16.0f * uiScale, 26.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, subLine, textMaxW).c_str(),
                textX, rowsTopY + 35.0f * uiScale, textMaxW, 22.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

            float curY = rowsTopY + cardH + 14.0f * uiScale;

            // Contextual quick action card (only when a captured password or alt-copy is available)
            if (AutoLoginEngine::HasPendingPrompt())
            {
                const float bannerH = 46.0f * uiScale;
                const float saveBtnW = 104.0f * uiScale;
                const float disBtnW  = 92.0f * uiScale;
                DrawUtils::DrawRoundedRect(pDevice, col1X, curY, pageW, bannerH, 6.0f * uiScale, 0x2222C55E);
                DrawUtils::DrawRoundedBorder(pDevice, col1X, curY, pageW, bannerH, 6.0f * uiScale, 1.0f * uiScale, 0x5522C55E);
                DrawTextStr(g_pFont, "Captured login password ready", col1X + 14.0f * uiScale, curY,
                    pageW - saveBtnW - disBtnW - 36.0f * uiScale, bannerH,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_GREEN);

                const float bH = 28.0f * uiScale;
                const float bY = curY + (bannerH - bH) * 0.5f;
                if (DrawPillBtn(pDevice, col1X + pageW - saveBtnW - disBtnW - 18.0f * uiScale, bY, saveBtnW, bH, uiScale,
                    "Save", COL_ACCENT, COL_ACCENT_H, 0xFFFFFFFF, mx, my, lmbClicked))
                {
                    AutoLoginEngine::AcceptPendingCapture();
                }
                if (DrawPillBtn(pDevice, col1X + pageW - disBtnW - 10.0f * uiScale, bY, disBtnW, bH, uiScale,
                    "Never", 0xFF232531, 0xFF323546, COL_TEXT2, mx, my, lmbClicked))
                {
                    AutoLoginEngine::RejectPendingCapture(true);
                }
                curY += bannerH + 10.0f * uiScale;
            }

            // Section header separating current session from options
            DrawUtils::DrawFilledBox(pDevice, col1X, curY + 6.0f * uiScale, 3.0f * uiScale, 14.0f * uiScale, COL_ACCENT);
            DrawTextStr(g_pSmallFont, "OPTIONS", col1X + 12.0f * uiScale, curY, pageW - 12.0f * uiScale, 26.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            curY += 28.0f * uiScale;

            const float optH = 48.0f * uiScale;
            const float optGap = 4.0f * uiScale;
            auto drawOpt = [&](const char* name, bool& val) {
                if (ModuriNav::SettingsRows::option(pDevice, g_pFont, name, val, col1X, curY, pageW, optH, mx, my, lmbClicked))
                {
                    val = !val;
                    dirty = true;
                }
                curY += optH + optGap;
            };

            drawOpt("AutoLogin", cfg.enabled);
            drawOpt("Auto-Submit Login", cfg.autoSubmit);

            char delayBuf[32];
            std::snprintf(delayBuf, sizeof(delayBuf), "%d ms", cfg.submitDelayMs);
            float norm = static_cast<float>(cfg.submitDelayMs - 100) / 1400.0f;
            float newNorm = ModuriNav::SettingsRows::slider(
                pDevice, g_pFont, "Submit Delay", delayBuf, col1X, curY, pageW, optH,
                norm, mx, my, lmbDown, lmbClicked, g_activeSlider, 1, -1);
            if (fabsf(newNorm - norm) > 0.0001f)
            {
                int snapped = 100 + 50 * static_cast<int>(newNorm * 28.0f + 0.5f);
                snapped = std::clamp(snapped, 100, 1500);
                if (snapped != cfg.submitDelayMs)
                {
                    cfg.submitDelayMs = snapped;
                    dirty = true;
                }
            }
            curY += optH + optGap;

            drawOpt("Capture Password on Login", cfg.captureOnLogin);
            const float actionYLimit = rowsTopY + static_cast<float>(maxRows) * (btnH + gap) - 62.0f * uiScale;
            if (curY + optH <= actionYLimit)
                drawOpt("Chat Notifications", cfg.chatNotifications);

            if (dirty)
            {
                Vault::SaveSettings();
                SettingsMenu::ShowToast("Saved", 1000);
            }
        }
        else
        {
            // TAB 1: ACCOUNTS — Structured Password Editor Card + Framed Scrollable Accounts List
            const float edCardY = rowsTopY;
            const float edCardH = 84.0f * uiScale;
            const float innerPad = 12.0f * uiScale;

            DrawUtils::DrawRoundedRect(pDevice, col1X, edCardY, pageW, edCardH, 6.0f * uiScale, 0xD8131520);
            DrawUtils::DrawRoundedBorder(pDevice, col1X, edCardY, pageW, edCardH, 6.0f * uiScale, 1.0f * uiScale,
                g_passFocused ? 0x88FF505E : 0x24FFFFFF);
            DrawUtils::DrawFilledBox(pDevice, col1X, edCardY + 10.0f * uiScale, 3.0f * uiScale, edCardH - 20.0f * uiScale, COL_ACCENT);

            // Card header: current account
            const float hdrRowY = edCardY + 8.0f * uiScale;
            const float hdrRowH = 24.0f * uiScale;
            std::string curHeader = session.valid()
                ? ((ro ? "Cont curent: " : "Current: ") + session.nickname + "  @  " + session.displayName)
                : (ro ? "Conecteaza-te la un server pentru a salva parola" : "Connect to a server to add an account");
            DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, curHeader, pageW - innerPad * 2.0f).c_str(),
                col1X + innerPad, hdrRowY, pageW - innerPad * 2.0f, hdrRowH,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);

            // Input field + Show + Save inside card
            const float edH   = 36.0f * uiScale;
            const float boxY  = edCardY + 36.0f * uiScale;
            const float boxX  = col1X + innerPad;
            const float showW = 62.0f * uiScale;
            const float saveW = 74.0f * uiScale;
            const float boxW  = pageW - innerPad * 2.0f - showW - saveW - 14.0f * uiScale;
            const bool overBox = Hit(mx, my, boxX, boxY, boxW, edH);
            if (lmbClicked)
                g_passFocused = overBox;

            DrawUtils::DrawRoundedRect(pDevice, boxX, boxY, boxW, edH, 5.0f * uiScale, 0xEE0B0D14);
            DrawUtils::DrawRoundedBorder(pDevice, boxX, boxY, boxW, edH, 5.0f * uiScale, 1.1f * uiScale,
                g_passFocused ? COL_ACCENT : 0x26FFFFFF);

            std::string shownText;
            DWORD shownCol = COL_TEXT;
            if (g_passInput.empty())
            {
                shownText = g_passFocused
                    ? (ro ? "Scrie parola + Enter..." : "Type password + Enter...")
                    : (ro ? "Introdu sau schimba parola..." : "Enter or update password...");
                shownCol = COL_MUTED;
            }
            else if (g_showPassPlain)
            {
                shownText = g_passInput;
            }
            else
            {
                shownText.assign(g_passInput.size(), '*');
            }

            if (g_passFocused && ((GetTickCount() / 500) % 2 == 0))
            {
                if (g_passInput.empty()) shownText = "|";
                else shownText.push_back('|');
                shownCol = COL_TEXT;
            }
            DrawTextRaw(g_pFont, TrimToWidth(g_pFont, shownText, boxW - 16.0f * uiScale).c_str(),
                boxX + 8.0f * uiScale, boxY, boxW - 16.0f * uiScale, edH,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, shownCol);

            if (DrawPillBtn(pDevice, boxX + boxW + 7.0f * uiScale, boxY, showW, edH, uiScale,
                g_showPassPlain ? "Hide" : "Show", 0xFF1A1D29, 0xFF262A3B, COL_TEXT2, mx, my, lmbClicked,
                true, 0x28FFFFFF, 0x44FFFFFF, COL_TEXT))
            {
                g_showPassPlain = !g_showPassPlain;
            }
            if (DrawPillBtn(pDevice, boxX + boxW + showW + 14.0f * uiScale, boxY, saveW, edH, uiScale,
                "Save", COL_ACCENT, COL_ACCENT_H, 0xFFFFFFFF, mx, my, lmbClicked))
            {
                SavePasswordFromEditor();
            }

            // Build flat, self-contained account rows (active account first; server shown directly under nickname)
            struct ListItem
            {
                std::string serverKey;
                std::string displayName;
                std::string nickname;
                bool enabled = true;
                bool isCurrent = false;
            };
            std::vector<ListItem> items;
            for (const auto& srv : Vault::Servers())
            {
                for (const auto& acc : srv.accounts)
                {
                    if (acc.dpapiHex.empty()) continue;
                    ListItem li;
                    li.serverKey = srv.serverKey;
                    li.displayName = !srv.displayName.empty() ? srv.displayName : srv.serverKey;
                    li.nickname = acc.nickname;
                    li.enabled = acc.enabled;
                    li.isCurrent = session.valid() &&
                                   (_stricmp(acc.nickname.c_str(), session.nickname.c_str()) == 0) &&
                                   (Vault::FindServer(session.serverKey, session.ipPort) == &srv);
                    items.push_back(std::move(li));
                }
            }
            // Keep the currently active account pinned at the top of the list
            std::stable_sort(items.begin(), items.end(), [](const ListItem& a, const ListItem& b) {
                return a.isCurrent && !b.isCurrent;
            });
            const int totalAccounts = static_cast<int>(items.size());

            // Dynamically grow the Saved Accounts list downward when there are more accounts
            const float cardTop = edCardY + edCardH + 14.0f * uiScale;
            const float listHdrH = 36.0f * uiScale;
            const float accH = 56.0f * uiScale;
            const float desiredRowsH = items.empty()
                ? (104.0f * uiScale)
                : (static_cast<float>(items.size()) * accH + 6.0f * uiScale);
            const float desiredCardH = listHdrH + 2.0f * uiScale + desiredRowsH;
            const float maxActionY = (std::max)(baseActionY, screenH - btnH - 44.0f * uiScale);
            actionY = std::clamp(cardTop + desiredCardH + 64.0f * uiScale, baseActionY, maxActionY);

            const float cardBot = actionY - 64.0f * uiScale;
            const float cardListH = (std::max)(120.0f * uiScale, cardBot - cardTop);

            DrawUtils::DrawRoundedRect(pDevice, col1X, cardTop, pageW, cardListH, 6.0f * uiScale, 0xD20E1018);

            // Table Header Bar (top corners match outer card radius; border drawn on top at the end)
            DrawUtils::DrawTopRoundedRect(pDevice, col1X, cardTop, pageW, listHdrH, 6.0f * uiScale, 0xFF161824);
            DrawUtils::DrawFilledBox(pDevice, col1X + 1.0f, cardTop + listHdrH, pageW - 2.0f, 1.0f, 0x22FFFFFF);

            const char* listTitle = ro ? "CONTURI SALVATE" : "SAVED ACCOUNTS";
            const float titleW = MeasureTextRaw(g_pSmallFont, listTitle);
            DrawTextRaw(g_pSmallFont, listTitle, col1X + innerPad, cardTop, titleW + 8.0f * uiScale, listHdrH,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);

            // Account count pill badge
            char cntTxt[16];
            std::snprintf(cntTxt, sizeof(cntTxt), "%d", totalAccounts);
            const float cntW = (std::max)(24.0f * uiScale, MeasureTextRaw(g_pSmallFont, cntTxt) + 14.0f * uiScale);
            const float cntH = 20.0f * uiScale;
            const float cntX = col1X + innerPad + titleW + 10.0f * uiScale;
            const float cntY = cardTop + (listHdrH - cntH) * 0.5f;
            DrawUtils::DrawRoundedRect(pDevice, cntX, cntY, cntW, cntH, 10.0f * uiScale, totalAccounts > 0 ? 0x33FF505E : 0x22FFFFFF);
            DrawTextRaw(g_pSmallFont, cntTxt, cntX, cntY, cntW, cntH,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, totalAccounts > 0 ? COL_ACCENT_H : COL_MUTED);

            // Column headers aligned over Status toggle and Action button
            DrawTextStr(g_pSmallFont, "STATUS", col1X + pageW - 154.0f * uiScale, cardTop, 64.0f * uiScale, listHdrH,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            DrawTextStr(g_pSmallFont, "ACTION", col1X + pageW - 84.0f * uiScale, cardTop, 72.0f * uiScale, listHdrH,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

            const float listTop = cardTop + listHdrH + 1.0f;
            const float listBot = cardBot - 4.0f * uiScale;
            const float listH   = (std::max)(60.0f * uiScale, listBot - listTop);

            if (items.empty())
            {
                const float midY = listTop + listH * 0.5f - 28.0f * uiScale;
                DrawTextStr(g_pFont, "No saved accounts yet.", col1X, midY, pageW, 28.0f * uiScale,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);
                DrawTextStr(g_pSmallFont, "Log into a server or enter your password above.", col1X, midY + 30.0f * uiScale, pageW, 24.0f * uiScale,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }
            else
            {
                const float totalH = static_cast<float>(items.size()) * accH;
                const float maxScroll = (std::max)(0.0f, totalH - listH);
                g_accountsScrollY = std::clamp(g_accountsScrollY, 0.0f, maxScroll);

                DWORD prevScissor = 0;
                RECT prevScissorRc{};
                pDevice->GetRenderState(D3DRS_SCISSORTESTENABLE, &prevScissor);
                pDevice->GetScissorRect(&prevScissorRc);
                RECT clipRc{ LONG(col1X + 1.0f), LONG(listTop), LONG(col1X + pageW - 1.0f), LONG(listBot) };
                pDevice->SetScissorRect(&clipRc);
                pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);

                const float rightPad = (maxScroll > 1.0f) ? 12.0f * uiScale : 0.0f;
                float curY = listTop - g_accountsScrollY;

                std::string toggleSrv, toggleNick;
                bool toggleTarget = false;
                std::string deleteSrv, deleteNick;
                const DWORD now = GetTickCount();

                for (size_t idx = 0; idx < items.size(); ++idx)
                {
                    const auto& it = items[idx];
                    const float h = accH;
                    if (curY + h >= listTop && curY <= listBot)
                    {
                        const bool inClip = (my >= listTop && my <= listBot);
                        const bool overRow = inClip && Hit(mx, my, col1X + 1.0f, curY, pageW - 2.0f - rightPad, h);
                        if (it.isCurrent)
                        {
                            DrawUtils::DrawFilledBox(pDevice, col1X + 1.0f, curY, pageW - 2.0f - rightPad, h, overRow ? 0x2022C55E : 0x1322C55E);
                            DrawUtils::DrawFilledBox(pDevice, col1X + 1.0f, curY + 8.0f * uiScale, 3.0f * uiScale, h - 16.0f * uiScale, COL_GREEN);
                        }
                        else if (overRow)
                        {
                            DrawUtils::DrawFilledBox(pDevice, col1X + 1.0f, curY, pageW - 2.0f - rightPad, h, 0x10FFFFFF);
                        }
                        else if ((idx % 2) == 1)
                        {
                            DrawUtils::DrawFilledBox(pDevice, col1X + 1.0f, curY, pageW - 2.0f - rightPad, h, 0x05FFFFFF);
                        }
                        if (idx + 1 < items.size())
                            DrawUtils::DrawFilledBox(pDevice, col1X + 12.0f * uiScale, curY + h - 1.0f, pageW - 24.0f * uiScale - rightPad, 1.0f, 0x1AFFFFFF);

                        // Avatar initial badge
                        const float avSize = 30.0f * uiScale;
                        const float avX = col1X + 12.0f * uiScale;
                        const float avY = curY + (h - avSize) * 0.5f;
                        DrawUtils::DrawRoundedRect(pDevice, avX, avY, avSize, avSize, 6.0f * uiScale,
                            it.isCurrent ? 0x3322C55E : (it.enabled ? 0x26FF505E : 0x1EFFFFFF));
                        char initial[2] = { it.nickname.empty() ? '?' : static_cast<char>(toupper(static_cast<unsigned char>(it.nickname[0]))), '\0' };
                        DrawTextRaw(g_pFont, initial, avX, avY, avSize, avSize,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                            it.isCurrent ? COL_GREEN : (it.enabled ? COL_ACCENT_H : COL_MUTED));

                        // Right-side controls: Capsule Switch + Delete button
                        const float delW = 72.0f * uiScale;
                        const float delH = 28.0f * uiScale;
                        const float delX = col1X + pageW - rightPad - delW - 12.0f * uiScale;
                        const float delY = curY + (h - delH) * 0.5f;

                        const float capW = 44.0f * uiScale;
                        const float capH = 24.0f * uiScale;
                        const float capX = delX - capW - 16.0f * uiScale;
                        const float capY = curY + (h - capH) * 0.5f;

                        // Line 1: Nickname (+ compact green ACTIVE pill if current session)
                        // Line 2: Server display name (clean & unmistakable, no redundant "AutoLogin enabled")
                        const float nameX = avX + avSize + 10.0f * uiScale;
                        const float textAreaW = capX - nameX - 10.0f * uiScale;

                        float badgeSpace = 0.0f;
                        const char* activeTag = ro ? "ACTIV" : "ACTIVE";
                        const float badgeW = MeasureTextRaw(g_pSmallFont, activeTag) + 12.0f * uiScale;
                        if (it.isCurrent)
                            badgeSpace = badgeW + 8.0f * uiScale;

                        const std::string trimmedNick = TrimToWidth(g_pFont, it.nickname, textAreaW - badgeSpace);
                        DrawTextRaw(g_pFont, trimmedNick.c_str(),
                            nameX, curY + 7.0f * uiScale, textAreaW - badgeSpace, 22.0f * uiScale,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                            it.enabled ? COL_TEXT : COL_MUTED);

                        if (it.isCurrent)
                        {
                            const float nickW = MeasureTextRaw(g_pFont, trimmedNick.c_str());
                            const float bx = nameX + nickW + 7.0f * uiScale;
                            const float bh = 17.0f * uiScale;
                            const float by = curY + 9.5f * uiScale;
                            DrawUtils::DrawRoundedRect(pDevice, bx, by, badgeW, bh, 4.0f * uiScale, 0x2E22C55E);
                            DrawTextRaw(g_pSmallFont, activeTag, bx, by, badgeW, bh,
                                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_GREEN);
                        }

                        DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, it.displayName, textAreaW).c_str(),
                            nameX, curY + 30.0f * uiScale, textAreaW, 19.0f * uiScale,
                            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                            it.enabled ? COL_MUTED : 0xFF6B6F7D);

                        // Capsule toggle switch (matches MODURI.RO SettingsRows)
                        const bool overCap = inClip && Hit(mx, my, capX - 4.0f * uiScale, capY - 4.0f * uiScale, capW + 8.0f * uiScale, capH + 8.0f * uiScale);
                        ModuriNav::SettingsRows::capsule(pDevice, capX, capY, capW, capH, capH * 0.5f,
                            it.enabled ? (overCap ? COL_ACCENT_H : COL_ACCENT) : (overCap ? 0xFF666A78 : 0xFF4F5360));
                        const float knobSize = 18.0f * uiScale;
                        const float knobX = it.enabled ? (capX + capW - knobSize - 3.0f * uiScale) : (capX + 3.0f * uiScale);
                        ModuriNav::SettingsRows::capsule(pDevice, knobX, capY + 3.0f * uiScale, knobSize, knobSize, knobSize * 0.5f, 0xFFF9F8FA);
                        if (overCap && lmbClicked)
                        {
                            toggleSrv = it.serverKey;
                            toggleNick = it.nickname;
                            toggleTarget = !it.enabled;
                        }

                        const bool confirming = (now < g_confirmDelUntil) &&
                                                g_confirmDelSrv == it.serverKey &&
                                                g_confirmDelNick == it.nickname;
                        if (DrawPillBtn(pDevice, delX, delY, delW, delH, uiScale,
                            confirming ? "Confirm?" : "Delete",
                            confirming ? COL_RED : 0x18EF4444,
                            confirming ? 0xFFFF6B6B : 0x38EF4444,
                            confirming ? 0xFFFFFFFF : 0xFFFCA5A5, mx, my, inClip && lmbClicked,
                            true,
                            confirming ? 0xFFFF7A7A : 0x60EF4444,
                            confirming ? 0xFFFF9A9A : 0xCCEF4444,
                            0xFFFFFFFF))
                        {
                            if (confirming)
                            {
                                deleteSrv = it.serverKey;
                                deleteNick = it.nickname;
                                g_confirmDelUntil = 0;
                            }
                            else
                            {
                                g_confirmDelSrv = it.serverKey;
                                g_confirmDelNick = it.nickname;
                                g_confirmDelUntil = now + 3500;
                            }
                        }
                    }
                    curY += h;
                }

                pDevice->SetScissorRect(&prevScissorRc);
                pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, prevScissor);

                if (maxScroll > 1.0f)
                {
                    const float sbW = 4.0f * uiScale;
                    const float sbX = col1X + pageW - sbW - 4.0f * uiScale;
                    const float thumbH = (std::max)(26.0f * uiScale, listH * (listH / totalH));
                    const float thumbY = listTop + (g_accountsScrollY / maxScroll) * (listH - thumbH);
                    DrawUtils::DrawFilledBox(pDevice, sbX, listTop, sbW, listH, 0x1CFFFFFF);
                    DrawUtils::DrawFilledBox(pDevice, sbX, thumbY, sbW, thumbH, 0x66FFFFFF);
                }

                if (!toggleSrv.empty())
                {
                    Vault::SetAccountEnabled(toggleSrv, toggleNick, toggleTarget);
                    SettingsMenu::ShowToast("Saved", 1000);
                }
                if (!deleteSrv.empty())
                {
                    Vault::DeleteAccount(deleteSrv, deleteNick);
                    SettingsMenu::ShowToast("Account deleted", 1200);
                }
            }

            // Crisp outer rounded border drawn over header & rows so corners are never clipped
            DrawUtils::DrawRoundedBorder(pDevice, col1X, cardTop, pageW, cardListH, 6.0f * uiScale, 1.0f * uiScale, 0x22FFFFFF);
        }

        // 5. Local Encryption / Privacy Notice + Standard Bottom Action Row & Footer
        {
            const float infoH = 48.0f * uiScale;
            const float infoY = actionY - infoH - 8.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, col1X, infoY, pageW, infoH, 6.0f * uiScale, 0xB811161C);
            DrawUtils::DrawRoundedBorder(pDevice, col1X, infoY, pageW, infoH, 6.0f * uiScale, 1.0f * uiScale, 0x2622C55E);
            DrawUtils::DrawFilledBox(pDevice, col1X, infoY + 8.0f * uiScale, 3.0f * uiScale, infoH - 16.0f * uiScale, COL_GREEN);

            // Crisp vector padlock icon
            const float lkX = col1X + 16.0f * uiScale;
            const float lkCy = infoY + infoH * 0.5f;
            const float bw = 12.0f * uiScale, bh = 9.0f * uiScale;
            DrawUtils::DrawRoundedBorder(pDevice, lkX + 2.5f * uiScale, lkCy - 8.5f * uiScale, 7.0f * uiScale, 9.0f * uiScale, 3.5f * uiScale, 1.5f * uiScale, COL_GREEN);
            DrawUtils::DrawRoundedRect(pDevice, lkX, lkCy - 1.5f * uiScale, bw, bh, 2.0f * uiScale, COL_GREEN);
            DrawUtils::DrawFilledBox(pDevice, lkX + bw * 0.5f - 1.0f * uiScale, lkCy + 1.5f * uiScale, 2.0f * uiScale, 3.5f * uiScale, 0xFF11161C);

            const float tx = col1X + 38.0f * uiScale;
            const float tw = pageW - 48.0f * uiScale;
            const char* line1 = ro
                ? "Parole salvate local si criptate (Windows DPAPI)"
                : "Passwords saved locally & encrypted (Windows DPAPI)";
            const char* line2 = ro
                ? "Blocate pe acest PC, nu pot fi citite pe altul."
                : "Locked to this Windows user, even if folder is shared.";
            DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, line1, tw).c_str(),
                tx, infoY + 5.0f * uiScale, tw, 19.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT2);
            DrawTextRaw(g_pSmallFont, TrimToWidth(g_pSmallFont, line2, tw).c_str(),
                tx, infoY + 24.0f * uiScale, tw, 19.0f * uiScale,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }

        if (DrawActionBtn(pDevice, col1X, actionY, colW, btnH, "Reset to Defaults", COL_RED, mx, my, lmbClicked))
        {
            Vault::ResetSettingsDefaults();
            AutoLoginEngine::ClearWrongPasswordPause();
            SettingsMenu::ShowToast("Reset!", 1000);
        }
        if (DrawActionBtn(pDevice, col2X, actionY, colW, btnH, "Close", COL_ACCENT, mx, my, lmbClicked))
        {
            SettingsMenu::Close();
            return;
        }

        const float footY = actionY + btnH + 14.0f * uiScale;
        DrawTextStr(g_pSmallFont, "Auto-saved to .ini | /autologin  /mods", col1X, footY, pageW, 20.0f * uiScale,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);

        DrawUtils::DrawVectorCursor(pDevice, mx, my, uiScale);
    }
}

namespace SettingsMenu
{
    void Open(float /*x*/, float /*y*/)
    {
        ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::Count);
        g_isOpen = true;
        g_passFocused = false;
        g_wasLmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        g_wasEscDown = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        SampUtils::ToggleCursor(true);
        SampUtils::FreezeGameControls(true);
        g_freezeOwned = true;
    }

    void OpenTab(int tabIndex)
    {
        ModuriNav::SettingsRows::second = (tabIndex != 0);
        Open(-1.0f, -1.0f);
    }

    void Close()
    {
        if (!g_isOpen) return;
        g_isOpen = false;
        g_activeSlider = -1;
        ClearPassInput();
        if (g_freezeOwned)
        {
            SampUtils::FreezeGameControls(false);
            g_freezeOwned = false;
        }
        ModuriNav::NotifyMenuClosed();
        SampUtils::ToggleCursor(false);
    }

    bool IsOpen() { return g_isOpen; }

    void Toggle()
    {
        if (g_isOpen) Close();
        else Open(-1.0f, -1.0f);
    }

    void Shutdown()
    {
        Close();
        ReleaseResources();
    }

    void ShowToast(const std::string& text, DWORD durationMs)
    {
        g_toastText = text;
        g_toastUntil = GetTickCount() + durationMs;
    }

    bool HandleWndProc(HWND /*hWnd*/, UINT msg, WPARAM wParam, LPARAM /*lParam*/)
    {
        if (!g_isOpen)
            return false;

        if (msg == WM_MOUSEWHEEL)
        {
            const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            g_accountsScrollY -= static_cast<float>(delta) * 0.35f;
            if (g_accountsScrollY < 0.0f) g_accountsScrollY = 0.0f;
            return true;
        }

        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
        {
            if (wParam == VK_F8 || wParam == VK_SNAPSHOT || (msg == WM_SYSKEYDOWN && wParam == VK_RETURN))
                return false;

            if (g_passFocused)
            {
                if (wParam == VK_BACK)
                {
                    if (!g_passInput.empty()) g_passInput.pop_back();
                    return true;
                }
                if (wParam == VK_RETURN)
                {
                    SavePasswordFromEditor();
                    return true;
                }
                if (wParam == 'V' && (GetAsyncKeyState(VK_CONTROL) & 0x8000))
                {
                    std::string clip = ReadClipboardAscii();
                    for (char c : clip)
                    {
                        if (g_passInput.size() < 128) g_passInput.push_back(c);
                    }
                    if (!clip.empty()) SecureZeroMemory(clip.data(), clip.size());
                    return true;
                }
                if (wParam == VK_ESCAPE)
                {
                    g_passFocused = false;
                    return true;
                }
            }
            return true;
        }

        if (msg == WM_KEYUP || msg == WM_SYSKEYUP)
        {
            if (wParam == VK_ESCAPE)
                return true;
            return false;
        }

        if (msg == WM_CHAR)
        {
            if (g_passFocused)
            {
                unsigned char ch = static_cast<unsigned char>(wParam & 0xFF);
                if (ch >= 0x20 && ch <= 0x7E && g_passInput.size() < 128)
                    g_passInput.push_back(static_cast<char>(ch));
            }
            return true;
        }

        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_MOUSEMOVE)
            return true;

        return false;
    }

    void OnLostDevice()
    {
        ReleaseResources();
    }

    void OnResetDevice()
    {
    }

    void RenderOverlay(IDirect3DDevice9* pDevice)
    {
        if (!pDevice) return;

        const bool hasToast = (!g_toastText.empty() && GetTickCount() <= g_toastUntil);
        const bool hasBar   = (!g_isOpen && AutoLoginEngine::HasPendingPrompt());
        if (!g_isOpen && !hasToast && !hasBar)
            return;

        D3DVIEWPORT9 vp{};
        if (FAILED(pDevice->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240)
            return;

        EnsureStateBlock(pDevice);
        if (g_stateBlock) g_stateBlock->Capture();

        DrawUtils::Setup2DRenderState(pDevice);

        if (g_isOpen)
            RenderMenu(pDevice, vp);
        else if (hasBar)
            RenderSaveBar(pDevice, vp);

        if (hasToast)
            RenderToast(pDevice, vp);

        if (g_stateBlock) g_stateBlock->Apply();
        DrawUtils::InvalidateRenderWareCache();
    }
}

extern "C" __declspec(dllexport) const ModuriNav::ModuriDynamicModInfo* __cdecl Moduri_GetModInfo()
{
    static ModuriNav::ModuriDynamicModInfo info = {
        1,
        "autologin",
        "AutoLogin",
        "AutoLogin",
        false,
        &SettingsMenu::Open,
        &SettingsMenu::Close,
        &SettingsMenu::IsOpen,
        nullptr
    };
    return &info;
}
