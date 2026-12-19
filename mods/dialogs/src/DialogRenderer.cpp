#include "DialogRenderer.h"
#include "DialogParser.h"
#include "Config.h"
#include "DrawUtils.h"
#include "SampUtils.h"
#include "ModuriNav.h"
#include "../../../shared/EmbeddedInterFont.h"
#include "SettingsMenu.h"
#include "plugin.h"
#include "RenderWare.h"
#include "CTimer.h"
#include "CMenuManager.h"
#include "CPad.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    struct VisualMsgLine
    {
        std::vector<std::vector<ColorSpan>> cells;
        bool isEmpty = false;
        bool hasTabs = false;
    };

    struct TextInputState
    {
        std::string text;
        int caret = 0;
        int selAnchor = 0;
        float scrollX = 0.0f;
        bool focused = false;
        bool dragging = false;
        int maxBytes = 128;
        bool isPassword = false;
        bool revealPassword = false;
        DWORD blinkResetTick = 0;
        DWORD lastClickTick = 0;
        float lastClickX = 0.0f;

        void Reset(const std::string& initial, bool selectAll, int maxLen, bool password)
        {
            text = initial;
            if (static_cast<int>(text.size()) > maxLen)
                text.resize(maxLen);
            maxBytes = maxLen;
            isPassword = password;
            revealPassword = false;
            dragging = false;
            scrollX = 0.0f;
            caret = static_cast<int>(text.size());
            selAnchor = selectAll ? 0 : caret;
            blinkResetTick = GetTickCount();
        }

        bool HasSelection() const { return caret != selAnchor; }

        void GetSelectionRange(int& a, int& b) const
        {
            a = (std::min)(caret, selAnchor);
            b = (std::max)(caret, selAnchor);
            a = std::clamp(a, 0, static_cast<int>(text.size()));
            b = std::clamp(b, 0, static_cast<int>(text.size()));
        }

        void DeleteSelection()
        {
            if (!HasSelection())
                return;
            int a = 0, b = 0;
            GetSelectionRange(a, b);
            text.erase(static_cast<size_t>(a), static_cast<size_t>(b - a));
            caret = a;
            selAnchor = a;
        }

        void SelectAll()
        {
            selAnchor = 0;
            caret = static_cast<int>(text.size());
            blinkResetTick = GetTickCount();
        }

        std::string GetDisplayString() const
        {
            if (isPassword && !revealPassword)
                return std::string(text.size(), '*');
            return text;
        }
    };

    ID3DXFont* s_pBodyFont = nullptr;
    ID3DXFont* s_pBoldFont = nullptr;
    ID3DXFont* s_pSmallFont = nullptr;
    int s_loadedFontHeight = 0;
    bool s_fontResourceLoaded = false;

    void* s_currentDialogPtr = nullptr;
    DialogRenderer::FnDialogClose s_origCloseFn = nullptr;
    bool s_closingFromDetour = false;

    ParsedDialog s_dialog;
    bool s_hasDialog = false;
    bool s_layoutDirty = true;
    int s_lastFontSize = -1;
    int s_lastThemeStyle = -1;
    float s_lastScreenW = 0.0f;
    float s_lastScreenH = 0.0f;

    // Wrapped / measured layout data
    std::vector<VisualMsgLine> s_msgVisualLines;
    std::vector<float> s_msgTabColWidths;
    std::vector<float> s_listColWidths;
    std::vector<int> s_filteredRows; // indices into s_dialog.rows
    int s_selectedOriginalIndex = 0;

    float s_scrollY = 0.0f;
    float s_targetScrollY = 0.0f;
    float s_maxScrollY = 0.0f;

    bool s_searchOpen = false;
    TextInputState s_mainInput;
    TextInputState s_searchInput;

    // Geometry & interaction state (screen coordinates)
    float s_winX = -1.0f;
    float s_winY = -1.0f;
    float s_winW = 500.0f;
    float s_winH = 300.0f;
    float s_savedCustomX = -1.0f;
    float s_savedCustomY = -1.0f;
    bool s_hasCustomPos = false;

    bool s_draggingWin = false;
    float s_dragOffX = 0.0f;
    float s_dragOffY = 0.0f;

    bool s_draggingScrollbar = false;
    float s_scrollDragOffsetY = 0.0f;

    // Cached interactive rects from last Render() for accurate WndProc hit-testing
    struct RectF
    {
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        bool Contains(float px, float py) const
        {
            return w > 0.0f && h > 0.0f && px >= x && px <= x + w && py >= y && py <= y + h;
        }
    };

    RectF s_rcHeader;
    RectF s_rcBtnCloseX;
    RectF s_rcBtnGear;
    RectF s_rcBtnSearch;
    RectF s_rcBtnCopy;
    RectF s_rcSearchBox;
    RectF s_rcSearchClear;
    RectF s_rcBodyViewport;
    RectF s_rcScrollTrack;
    RectF s_rcScrollThumb;
    RectF s_rcInputBox;
    RectF s_rcInputClear;
    RectF s_rcInputEye;
    RectF s_rcAutoLoginCheck;
    RectF s_rcBtn1;
    RectF s_rcBtn2;
    int   s_autoLoginCheckDialogId = -1;
    bool  s_autoLoginCheckVisible  = false;
    bool  s_autoLoginCheckChecked  = false;
    bool  s_autoLoginCheckIsUpdate = false;
    float s_rowItemHPx = 32.0f;
    float s_rowStepPx = 34.0f;
    float s_headerTextPadding = 12.0f;

    struct DialogMetrics
    {
        bool compact = false;
        float padX = 14.0f;
        float headerH = 48.0f;
        float itemH = 32.0f;
        float itemGap = 2.0f;
        float rowStep = 34.0f;
        float searchH = 44.0f;
        float searchGap = 8.0f;
        float inputH = 44.0f;
        float btnH = 44.0f;
        float footerH = 64.0f;
        float radWin = 6.0f;
        float radCtrl = 3.0f;
    };

    DialogMetrics ComputeDialogMetrics(int theme, float fontH, float uiScale)
    {
        DialogMetrics m;
        m.compact = (theme == 2);
        m.padX = (m.compact ? 11.0f : 14.0f) * uiScale;
        m.headerH = (m.compact ? 42.0f : 48.0f) * uiScale;
        m.itemH = m.compact
            ? (std::max)(28.0f * uiScale, fontH + 6.0f * uiScale)
            : (std::max)(32.0f * uiScale, fontH + 8.0f * uiScale);
        m.itemGap = 0.0f;
        m.rowStep = m.itemH;
        m.searchH = (m.compact ? 38.0f : 44.0f) * uiScale;
        m.searchGap = (m.compact ? 6.0f : 8.0f) * uiScale;
        m.inputH = (m.compact ? 38.0f : 44.0f) * uiScale;
        m.btnH = m.compact ? (38.0f * uiScale) : (44.0f * uiScale);
        m.footerH = m.btnH + (m.compact ? 16.0f : 20.0f) * uiScale;
        m.radWin = 6.0f * uiScale;
        m.radCtrl = 3.0f * uiScale;
        return m;
    }

    DWORD s_openAnimTick = 0;
    DWORD s_lastShowTick = 0;
    DWORD s_lastRowClickTick = 0;
    int s_lastClickedRowOriginal = -1;
    DWORD s_copiedToastTick = 0;
    DWORD s_suppressEscUntilTick    = 0;
    DWORD s_suppressReturnUntilTick = 0;
    bool s_lmbWasDown = false;
    DWORD s_lastMainInputClickTick = 0;
    float s_lastMainInputClickX = 0.0f;

    float MeasureTextWidthRaw(ID3DXFont* pFont, const char* text, int len)
    {
        if (!pFont || !text || len <= 0)
            return 0.0f;

        // Append '|' sentinel so trailing spaces are included in DT_CALCRECT
        std::string tmp(text, static_cast<size_t>(len));
        tmp.push_back('|');

        RECT rc = { 0, 0, 0, 0 };
        pFont->DrawTextA(nullptr, tmp.c_str(), static_cast<int>(tmp.size()), &rc, DT_CALCRECT | DT_SINGLELINE | DT_EXPANDTABS, 0);

        RECT rcPipe = { 0, 0, 0, 0 };
        pFont->DrawTextA(nullptr, "|", 1, &rcPipe, DT_CALCRECT | DT_SINGLELINE, 0);

        const float w = static_cast<float>((rc.right - rc.left) - (rcPipe.right - rcPipe.left));
        return (w > 0.0f) ? w : 0.0f;
    }

    float MeasureSpansWidth(ID3DXFont* pFont, const std::vector<ColorSpan>& spans)
    {
        float total = 0.0f;
        for (const auto& sp : spans)
            total += MeasureTextWidthRaw(pFont, sp.text.c_str(), static_cast<int>(sp.text.size()));
        return total;
    }

    void DrawSpans(ID3DXFont* pFont, const std::vector<ColorSpan>& spans, float x, float y, float h,
                   DWORD defaultColor, float alphaMul, float maxRight = -1.0f)
    {
        if (!pFont)
            return;

        const float ellW = (maxRight > 0.0f) ? MeasureTextWidthRaw(pFont, "...", 3) : 0.0f;
        float curX = x;

        for (const auto& sp : spans)
        {
            if (sp.text.empty())
                continue;
            if (maxRight > 0.0f && curX >= maxRight)
                break;

            const float segW = MeasureTextWidthRaw(pFont, sp.text.c_str(), static_cast<int>(sp.text.size()));
            const DWORD col = DrawUtils::ScaleAlpha(sp.useDefaultColor ? defaultColor : sp.color, alphaMul);

            if (maxRight > 0.0f && curX + segW > maxRight)
            {
                const float avail = maxRight - curX - ellW;
                int lo = 0;
                int hi = static_cast<int>(sp.text.size());
                while (lo < hi)
                {
                    const int mid = (lo + hi + 1) / 2;
                    if (MeasureTextWidthRaw(pFont, sp.text.c_str(), mid) <= avail)
                        lo = mid;
                    else
                        hi = mid - 1;
                }
                std::string trunc = sp.text.substr(0, static_cast<size_t>(lo)) + "...";
                RECT rc = { static_cast<LONG>(curX), static_cast<LONG>(y), static_cast<LONG>(maxRight + 8.0f), static_cast<LONG>(y + h) };
                pFont->DrawTextA(nullptr, trunc.c_str(), static_cast<int>(trunc.size()), &rc,
                                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_EXPANDTABS, col);
                break;
            }

            RECT rc = {
                static_cast<LONG>(curX),
                static_cast<LONG>(y),
                static_cast<LONG>((maxRight > 0.0f) ? maxRight : (curX + segW + 12.0f)),
                static_cast<LONG>(y + h)
            };
            const UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_EXPANDTABS |
                             ((maxRight > 0.0f) ? 0u : DT_NOCLIP);
            pFont->DrawTextA(nullptr, sp.text.c_str(), static_cast<int>(sp.text.size()), &rc, fmt, col);
            curX += segW;
        }
    }

    std::string GetActiveKeyboardLangCode()
    {
        HKL hkl = GetKeyboardLayout(0);
        LANGID langId = LOWORD(reinterpret_cast<uintptr_t>(hkl));
        char buf[16] = { 0 };
        if (GetLocaleInfoA(MAKELCID(langId, SORT_DEFAULT), LOCALE_SISO639LANGNAME, buf, sizeof(buf)) > 0)
        {
            for (char* p = buf; *p; ++p)
            {
                if (*p >= 'a' && *p <= 'z')
                    *p = static_cast<char>(*p - ('a' - 'A'));
            }
            return std::string(buf);
        }
        return "EN";
    }

    void CopyToClipboard(const std::string& text)
    {
        if (!OpenClipboard(nullptr))
            return;
        EmptyClipboard();
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
        if (hMem)
        {
            void* dst = GlobalLock(hMem);
            if (dst)
            {
                memcpy(dst, text.c_str(), text.size() + 1);
                GlobalUnlock(hMem);
                SetClipboardData(CF_TEXT, hMem);
            }
            else
            {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }

    std::string ReadFromClipboard()
    {
        std::string result;
        if (!OpenClipboard(nullptr))
            return result;
        HANDLE hData = GetClipboardData(CF_TEXT);
        if (hData)
        {
            const char* p = static_cast<const char*>(GlobalLock(hData));
            if (p)
            {
                result = p;
                GlobalUnlock(hData);
            }
        }
        CloseClipboard();

        // Strip newlines from pasted single-line input
        result.erase(std::remove(result.begin(), result.end(), '\r'), result.end());
        result.erase(std::remove(result.begin(), result.end(), '\n'), result.end());
        return result;
    }

    bool s_loggedFonts = false;
    bool s_loggedFirstDraw = false;
    bool s_loggedOpaqueDraw = false;
    bool s_loggedMeasure = false;

    void WriteDiagLogV(const char* fmt, va_list ap)
    {
#ifdef _DEBUG
        char buf[512];
        vsnprintf(buf, sizeof(buf), fmt, ap);
        OutputDebugStringA(buf);
#else
        (void)fmt;
        (void)ap;
#endif
    }

    void WriteDiagLog(const char* fmt, ...)
    {
        va_list ap;
        va_start(ap, fmt);
        WriteDiagLogV(fmt, ap);
        va_end(ap);
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (!pDevice)
            return;

        if (!s_fontResourceLoaded)
        {
            s_fontResourceLoaded = ModuriFont::EnsureInterLoaded();
        }

        const float baseFs = static_cast<float>(Config::GetFontSize());
        const int targetH = std::clamp(static_cast<int>(baseFs * uiScale + 0.5f), 12, 72);
        const int targetBoldH = std::clamp(static_cast<int>((baseFs + 3.0f) * uiScale + 0.5f), 14, 82);
        const int targetSmallH = std::clamp(static_cast<int>((std::max)(11.0f, baseFs - 4.0f) * uiScale + 0.5f), 11, 62);
        if (s_pBodyFont && s_loadedFontHeight != targetH)
        {
            if (s_pBodyFont)  { s_pBodyFont->Release();  s_pBodyFont = nullptr; }
            if (s_pBoldFont)  { s_pBoldFont->Release();  s_pBoldFont = nullptr; }
            if (s_pSmallFont) { s_pSmallFont->Release(); s_pSmallFont = nullptr; }
            s_layoutDirty = true;
            s_loggedFonts = false;
        }
        s_loadedFontHeight = targetH;

        const char* face = s_fontResourceLoaded ? "Inter" : "Segoe UI";
        auto createF = [&](int h, UINT weight, ID3DXFont** out, const char* tag) {
            if (*out) return;
            HRESULT hr1 = D3DXCreateFontA(pDevice, h, 0, weight, 1, FALSE, DEFAULT_CHARSET,
                OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, out);
            HRESULT hr2 = S_OK;
            if (!*out)
                hr2 = D3DXCreateFontA(pDevice, h, 0, weight, 1, FALSE, DEFAULT_CHARSET,
                    OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", out);
            if (!s_loggedFonts)
                WriteDiagLog("[Dialogs] Font %s (h=%d, face=%s): ptr=%p hr1=0x%08X hr2=0x%08X",
                             tag, h, face, *out, static_cast<unsigned>(hr1), static_cast<unsigned>(hr2));
        };

        createF(targetH, FW_NORMAL, &s_pBodyFont, "Body");
        createF(targetBoldH, FW_SEMIBOLD, &s_pBoldFont, "Bold");
        createF(targetSmallH, FW_NORMAL, &s_pSmallFont, "Small");
        s_loggedFonts = true;
    }

    void WrapSingleCellSpans(const std::vector<ColorSpan>& spans, float maxWidth,
                             std::vector<std::vector<ColorSpan>>& outWrappedLines)
    {
        outWrappedLines.clear();
        if (!s_pBodyFont || maxWidth <= 40.0f)
        {
            outWrappedLines.push_back(spans);
            return;
        }

        std::vector<ColorSpan> currentLine;
        float curLineW = 0.0f;

        auto pushCurrentLine = [&]() {
            if (!currentLine.empty())
                outWrappedLines.push_back(std::move(currentLine));
            currentLine.clear();
            curLineW = 0.0f;
        };

        for (const auto& sp : spans)
        {
            if (sp.text.empty())
                continue;

            size_t pos = 0;
            while (pos < sp.text.size())
            {
                // Split by words/spaces while preserving exact whitespace
                size_t nextSpace = sp.text.find(' ', pos);
                std::string token;
                if (nextSpace == std::string::npos)
                {
                    token = sp.text.substr(pos);
                    pos = sp.text.size();
                }
                else
                {
                    token = sp.text.substr(pos, nextSpace - pos + 1);
                    pos = nextSpace + 1;
                }

                const float tokW = MeasureTextWidthRaw(s_pBodyFont, token.c_str(), static_cast<int>(token.size()));
                if (curLineW > 0.0f && curLineW + tokW > maxWidth)
                {
                    pushCurrentLine();
                }

                // If single word itself exceeds maxWidth, character-split it cleanly
                if (tokW > maxWidth && curLineW == 0.0f)
                {
                    size_t chStart = 0;
                    while (chStart < token.size())
                    {
                        size_t take = 1;
                        while (chStart + take < token.size())
                        {
                            float wTest = MeasureTextWidthRaw(s_pBodyFont, token.c_str() + chStart, static_cast<int>(take + 1));
                            if (wTest > maxWidth)
                                break;
                            ++take;
                        }
                        currentLine.push_back({ token.substr(chStart, take), sp.color, sp.useDefaultColor });
                        chStart += take;
                        if (chStart < token.size())
                            pushCurrentLine();
                    }
                    curLineW = currentLine.empty() ? 0.0f : MeasureSpansWidth(s_pBodyFont, currentLine);
                }
                else
                {
                    if (!currentLine.empty() && currentLine.back().color == sp.color &&
                        currentLine.back().useDefaultColor == sp.useDefaultColor)
                    {
                        currentLine.back().text += token;
                    }
                    else
                    {
                        currentLine.push_back({ token, sp.color, sp.useDefaultColor });
                    }
                    curLineW += tokW;
                }
            }
        }

        if (!currentLine.empty() || outWrappedLines.empty())
            outWrappedLines.push_back(std::move(currentLine));
    }

    void ApplySearchFilter(bool ensureValidSelection)
    {
        s_filteredRows.clear();
        const std::string needle = DialogParser::ToAsciiLower(s_searchInput.text);

        int foundPos = -1;
        for (int i = 0; i < static_cast<int>(s_dialog.rows.size()); ++i)
        {
            if (needle.empty() || s_dialog.rows[i].searchLower.find(needle) != std::string::npos)
            {
                if (s_dialog.rows[i].originalIndex == s_selectedOriginalIndex)
                    foundPos = static_cast<int>(s_filteredRows.size());
                s_filteredRows.push_back(i);
            }
        }

        if (ensureValidSelection)
        {
            if (s_filteredRows.empty())
            {
                s_selectedOriginalIndex = -1;
            }
            else if (foundPos < 0)
            {
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[0]].originalIndex;
            }
        }
    }

    void EnsureSelectedRowVisible()
    {
        if (s_selectedOriginalIndex < 0 || s_filteredRows.empty() || s_rcBodyViewport.h <= 1.0f)
            return;

        int visualIdx = -1;
        for (int i = 0; i < static_cast<int>(s_filteredRows.size()); ++i)
        {
            if (s_dialog.rows[s_filteredRows[i]].originalIndex == s_selectedOriginalIndex)
            {
                visualIdx = i;
                break;
            }
        }
        if (visualIdx < 0)
            return;

        const float rowTop = static_cast<float>(visualIdx) * s_rowStepPx;
        const float rowBot = rowTop + s_rowItemHPx;

        if (rowTop < s_targetScrollY)
            s_targetScrollY = rowTop;
        else if (rowBot > s_targetScrollY + s_rcBodyViewport.h)
            s_targetScrollY = rowBot - s_rcBodyViewport.h;

        s_targetScrollY = std::clamp(s_targetScrollY, 0.0f, s_maxScrollY);
    }

    void RebuildLayout(IDirect3DDevice9* /*pDevice*/, float screenW, float screenH, float uiScale)
    {
        if (!s_hasDialog || !s_pBodyFont)
            return;

        const DialogMetrics m = ComputeDialogMetrics(Config::GetThemeStyle(), static_cast<float>(s_loadedFontHeight), uiScale);
        const float fontH = static_cast<float>(s_loadedFontHeight);
        s_rowItemHPx = m.itemH;
        s_rowStepPx = m.rowStep;

        const bool isListStyle = (s_dialog.style == SampDialogStyle::List ||
                                  s_dialog.style == SampDialogStyle::TabList ||
                                  s_dialog.style == SampDialogStyle::TabListHeaders);
        const bool isInputStyle = (s_dialog.style == SampDialogStyle::Input ||
                                   s_dialog.style == SampDialogStyle::Password);

        const float maxAllowedW = std::clamp(screenW * (isListStyle ? 0.78f : 0.68f), 460.0f * uiScale, 960.0f * uiScale);
        const float minAllowedW = std::clamp(440.0f * uiScale, 300.0f, maxAllowedW);

        // Title + buttons minimum width
        const float titleW = MeasureSpansWidth(s_pBoldFont ? s_pBoldFont : s_pBodyFont, s_dialog.captionSpans) + 148.0f * uiScale;
        const float btn1MeasW = MeasureTextWidthRaw(s_pBodyFont, s_dialog.button1.c_str(), static_cast<int>(s_dialog.button1.size()));
        const float btn1W = (std::max)(118.0f * uiScale, btn1MeasW + 40.0f * uiScale);
        const float btn2W = s_dialog.button2.empty() ? 0.0f : (std::max)(118.0f * uiScale, MeasureTextWidthRaw(s_pBodyFont, s_dialog.button2.c_str(), static_cast<int>(s_dialog.button2.size())) + 40.0f * uiScale);
        const float buttonsMinW = btn1W + (btn2W > 0.0f ? btn2W + 12.0f * uiScale : 0.0f) + m.padX * 2.0f;

        if (!s_loggedMeasure)
        {
            s_loggedMeasure = true;
            RECT rcTest = { 0, 0, 0, 0 };
            int calcRet = s_pBodyFont ? s_pBodyFont->DrawTextA(nullptr, s_dialog.button1.c_str(), -1, &rcTest, DT_CALCRECT | DT_SINGLELINE, 0) : -1;
            const float row0W = (!s_dialog.rows.empty() && !s_dialog.rows[0].columns.empty())
                                    ? MeasureSpansWidth(s_pBodyFont, s_dialog.rows[0].columns[0])
                                    : -1.0f;
            WriteDiagLog("[Dialogs] MeasureTest: b1='%s' measW=%.1f calcRet=%d rc=(%ld,%ld) row0W=%.1f",
                         s_dialog.button1.c_str(), btn1MeasW, calcRet, rcTest.right, rcTest.bottom, row0W);
        }

        float desiredWinW = (std::max)(minAllowedW, (std::max)(titleW, buttonsMinW));

        if (!isListStyle)
        {
            // MsgBox / Input / Password
            s_msgTabColWidths.clear();
            float naturalBodyW = isInputStyle ? 440.0f * uiScale : 360.0f * uiScale;

            // Measure tab column widths if any line contains tabs
            for (const auto& line : s_dialog.msgLines)
            {
                if (line.isEmpty)
                    continue;
                if (line.tabCells.size() > 1)
                {
                    if (s_msgTabColWidths.size() < line.tabCells.size())
                        s_msgTabColWidths.resize(line.tabCells.size(), 0.0f);

                    float lineTotalW = 0.0f;
                    for (size_t c = 0; c < line.tabCells.size(); ++c)
                    {
                        const float cw = MeasureSpansWidth(s_pBodyFont, line.tabCells[c]) + 22.0f * uiScale;
                        if (cw > s_msgTabColWidths[c])
                            s_msgTabColWidths[c] = cw;
                        lineTotalW += s_msgTabColWidths[c];
                    }
                    naturalBodyW = (std::max)(naturalBodyW, lineTotalW);
                }
                else if (!line.tabCells.empty())
                {
                    naturalBodyW = (std::max)(naturalBodyW, MeasureSpansWidth(s_pBodyFont, line.tabCells[0]) + 16.0f * uiScale);
                }
            }

            const float scrollReserve = 16.0f * uiScale;
            desiredWinW = std::clamp((std::max)(desiredWinW, naturalBodyW + m.padX * 2.0f + scrollReserve), minAllowedW, maxAllowedW);

            // Wrap lines to inner viewport width
            const float innerWrapW = desiredWinW - m.padX * 2.0f - scrollReserve - 8.0f * uiScale;
            s_msgVisualLines.clear();
            for (const auto& line : s_dialog.msgLines)
            {
                if (line.isEmpty)
                {
                    VisualMsgLine vl;
                    vl.isEmpty = true;
                    s_msgVisualLines.push_back(std::move(vl));
                }
                else if (line.tabCells.size() > 1)
                {
                    VisualMsgLine vl;
                    vl.cells = line.tabCells;
                    vl.hasTabs = true;
                    s_msgVisualLines.push_back(std::move(vl));
                }
                else if (!line.tabCells.empty())
                {
                    std::vector<std::vector<ColorSpan>> wrapped;
                    WrapSingleCellSpans(line.tabCells[0], innerWrapW, wrapped);
                    for (auto& wl : wrapped)
                    {
                        VisualMsgLine vl;
                        vl.cells.push_back(std::move(wl));
                        s_msgVisualLines.push_back(std::move(vl));
                    }
                }
            }

            // Cap tab column widths proportionally if sum exceeds innerWrapW
            if (!s_msgTabColWidths.empty())
            {
                float sumTabs = 0.0f;
                for (float cw : s_msgTabColWidths) sumTabs += cw;
                if (sumTabs > innerWrapW && sumTabs > 1.0f)
                {
                    const float ratio = innerWrapW / sumTabs;
                    for (float& cw : s_msgTabColWidths) cw *= ratio;
                }
            }

            const float msgLineH = fontH + 5.0f * uiScale;
            const float rawMsgH = static_cast<float>(s_msgVisualLines.size()) * msgLineH + 14.0f * uiScale;
            const float checkBlockH = (isInputStyle && s_autoLoginCheckVisible) ? (34.0f * uiScale) : 0.0f;
            const float inputBlockH = isInputStyle ? (m.inputH + checkBlockH + (s_msgVisualLines.empty() ? 0.0f : 12.0f * uiScale)) : 0.0f;
            const float maxBodyH = screenH * 0.62f - m.headerH - m.footerH - inputBlockH;
            const float bodyH = (s_msgVisualLines.empty() && isInputStyle) ? 0.0f : std::clamp(rawMsgH, msgLineH * 2.0f, (std::max)(msgLineH * 2.0f, maxBodyH));

            s_winW = desiredWinW;
            s_winH = m.headerH + m.padX * 0.65f + bodyH + inputBlockH + m.footerH + m.padX * 0.45f;
        }
        else
        {
            // LIST / TABLIST / TABLIST_HEADERS
            const int cols = (std::max)(1, s_dialog.columnCount);
            s_listColWidths.assign(static_cast<size_t>(cols), 60.0f * uiScale);

            const float cellPad = 28.0f * uiScale;
            if (s_dialog.hasHeaders)
            {
                for (int c = 0; c < cols && c < static_cast<int>(s_dialog.headerColumns.size()); ++c)
                {
                    const float w = MeasureSpansWidth(s_pBoldFont ? s_pBoldFont : s_pBodyFont, s_dialog.headerColumns[c]) + cellPad;
                    s_listColWidths[c] = (std::max)(s_listColWidths[c], w);
                }
            }
            for (const auto& row : s_dialog.rows)
            {
                for (int c = 0; c < cols && c < static_cast<int>(row.columns.size()); ++c)
                {
                    const float w = MeasureSpansWidth(s_pBodyFont, row.columns[c]) + cellPad;
                    s_listColWidths[c] = (std::max)(s_listColWidths[c], w);
                }
            }

            float totalColsW = 0.0f;
            for (float cw : s_listColWidths) totalColsW += cw;

            const float chromeOverhead = m.padX * 2.0f + 18.0f * uiScale;
            desiredWinW = std::clamp((std::max)(desiredWinW, totalColsW + chromeOverhead), minAllowedW, maxAllowedW);

            const float availColsW = desiredWinW - chromeOverhead;
            if (totalColsW > availColsW && totalColsW > 1.0f)
            {
                const float ratio = availColsW / totalColsW;
                for (float& cw : s_listColWidths) cw *= ratio;
            }
            else if (cols == 1)
            {
                s_listColWidths[0] = availColsW;
            }
            else if (totalColsW < availColsW)
            {
                const float extra = (availColsW - totalColsW) / static_cast<float>(cols);
                for (float& cw : s_listColWidths) cw += extra;
            }

            const bool showSearch = (Config::GetSearchMode() == 2) ||
                                    (Config::GetSearchMode() != 3 && s_searchOpen);
            const float searchBarH = showSearch ? (m.searchH + m.searchGap) : 0.0f;
            const float tabHdrH = s_dialog.hasHeaders ? (32.0f * uiScale + 4.0f * uiScale) : 0.0f;

            const int visibleCount = (std::max)(1, static_cast<int>(s_filteredRows.size()));
            const int targetRows = (std::max)(3, (std::min)(visibleCount, 10));
            const float rawListH = static_cast<float>(targetRows) * m.rowStep;
            const float maxListH = (std::max)(m.rowStep * 3.0f, screenH * 0.66f - m.headerH - searchBarH - tabHdrH - m.footerH);
            const float listBodyH = std::clamp(rawListH, m.itemH * 3.0f, maxListH);

            s_winW = desiredWinW;
            s_winH = m.headerH + m.padX * 0.6f + searchBarH + tabHdrH + listBodyH + m.footerH + m.padX * 0.4f;
        }

        if (Config::GetRememberPos() && s_hasCustomPos)
        {
            s_winX = s_savedCustomX;
            s_winY = s_savedCustomY;
        }
        else if (s_winX < 0.0f || s_winY < 0.0f)
        {
            s_winX = (screenW - s_winW) * 0.5f;
            s_winY = (screenH - s_winH) * 0.5f;
        }
        else
        {
            // Keep centered whenever dialog size changes significantly unless user actively dragged it
            if (!s_draggingWin && !Config::GetRememberPos())
            {
                s_winX = (screenW - s_winW) * 0.5f;
                s_winY = (screenH - s_winH) * 0.5f;
            }
        }

        s_winX = std::clamp(s_winX, 8.0f, (std::max)(8.0f, screenW - s_winW - 8.0f));
        s_winY = std::clamp(s_winY, 8.0f, (std::max)(8.0f, screenH - s_winH - 8.0f));

        s_layoutDirty = false;
        s_lastFontSize = Config::GetFontSize();
        s_lastThemeStyle = Config::GetThemeStyle();
        s_lastScreenW = screenW;
        s_lastScreenH = screenH;
    }

    void SubmitDialog(char button)
    {
        if (!s_currentDialogPtr || !s_origCloseFn)
            return;

        WriteDiagLog("[Dialogs] SubmitDialog button=%d id=%d", static_cast<int>(button), s_dialog.id);

        if (button == 0 && (GetAsyncKeyState(VK_ESCAPE) & 0x8000))
        {
            s_suppressEscUntilTick = GetTickCount() + 260;
        }
        if (button == 1 && (GetAsyncKeyState(VK_RETURN) & 0x8000))
        {
            s_suppressReturnUntilTick = GetTickCount() + 300;
        }

        s_closingFromDetour = false;
        void* pDlg = s_currentDialogPtr;
        // Sync input into SA-MP's CDXUTEditBox and mark our dialog closed first,
        // then invoke CDialog::Close through its entry point so other hooked plugins
        // (e.g. AutoLogin.asi) always observe the submit regardless of load order.
        DialogRenderer::OnDialogClose(pDlg, button);
        const uintptr_t closeAddr = SampUtils::GetDialogCloseAddr();
        if (closeAddr)
        {
            reinterpret_cast<void(__thiscall*)(void*, char)>(closeAddr)(pDlg, button);
        }
        else
        {
            s_origCloseFn(pDlg, button);
        }
    }

    void DrawDialogFooterButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* label,
                                const RectF& rcBtn, float uiScale, float fgAlpha,
                                float mouseX, float mouseY, bool lmbDown,
                                DWORD colBtn, DWORD colBtnHover, DWORD colBtnAct,
                                DWORD colBorder, DWORD colBorderHover, DWORD colText)
    {
        const bool hov = rcBtn.Contains(mouseX, mouseY);
        const DWORD fill = (hov && lmbDown) ? colBtnAct : (hov ? colBtnHover : colBtn);
        const DWORD bor = hov ? colBorderHover : colBorder;
        const float rad = 3.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, rcBtn.x, rcBtn.y, rcBtn.w, rcBtn.h, rad, fill);
        DrawUtils::DrawRoundedBorder(pDevice, rcBtn.x, rcBtn.y, rcBtn.w, rcBtn.h, rad, 1.0f * uiScale, bor);

        if (pFont && label && label[0])
        {
            RECT rcTxt = { static_cast<LONG>(rcBtn.x), static_cast<LONG>(rcBtn.y),
                           static_cast<LONG>(rcBtn.x + rcBtn.w), static_cast<LONG>(rcBtn.y + rcBtn.h) };
            pFont->DrawTextA(nullptr, label, -1, &rcTxt, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                             DrawUtils::ScaleAlpha(colText, fgAlpha));
        }
    }

    void DrawTextInputWidget(IDirect3DDevice9* pDevice, ID3DXFont* pFont, ID3DXFont* pSmallFont,
                             TextInputState& st, const RectF& box, const char* placeholder,
                             RectF& outClearRect, RectF& outEyeRect, bool showLangBadge,
                             float mouseX, float mouseY, float uiScale, float alphaMul,
                             DWORD accentCol, DWORD bgPanelCol, DWORD borderCol, DWORD textCol, DWORD mutedCol)
    {
        const float rad = 3.0f * uiScale;
        const bool hovered = box.Contains(mouseX, mouseY);
        const DWORD fillCol = DrawUtils::ScaleAlpha(D3DCOLOR_ARGB(255, 5, 5, 9), alphaMul);
        const DWORD borHoverCol = DrawUtils::MakeColor(255, 52, 54, 74, alphaMul);
        const DWORD borFocusedCol = DrawUtils::MakeColor(255, 68, 71, 95, alphaMul);
        const DWORD borCol = st.focused ? borFocusedCol
                                        : (hovered ? borHoverCol : DrawUtils::ScaleAlpha(borderCol, alphaMul));

        DrawUtils::DrawRoundedRect(pDevice, box.x, box.y, box.w, box.h, rad, fillCol);
        DrawUtils::DrawRoundedBorder(pDevice, box.x, box.y, box.w, box.h, rad, 1.0f * uiScale, borCol);

        float rightReserved = 10.0f * uiScale;

        outEyeRect = {};
        if (st.isPassword)
        {
            const float eyeW = 24.0f * uiScale;
            outEyeRect = { box.x + box.w - rightReserved - eyeW, box.y + 4.0f * uiScale, eyeW, box.h - 8.0f * uiScale };
            const bool eyeHov = outEyeRect.Contains(mouseX, mouseY);
            const DWORD eyeCol = DrawUtils::ScaleAlpha(eyeHov || st.revealPassword ? textCol : mutedCol, alphaMul);
            DrawUtils::DrawIconEye(pDevice, outEyeRect.x + eyeW * 0.5f, box.y + box.h * 0.5f, uiScale, st.revealPassword, eyeCol);
            rightReserved += eyeW + 4.0f * uiScale;
        }

        if (showLangBadge && pSmallFont)
        {
            const std::string lang = GetActiveKeyboardLangCode();
            const float badgeW = 28.0f * uiScale;
            const float badgeH = 20.0f * uiScale;
            const float bx = box.x + box.w - rightReserved - badgeW;
            const float by = box.y + (box.h - badgeH) * 0.5f;
            DrawUtils::DrawRoundedRect(pDevice, bx, by, badgeW, badgeH, 3.0f * uiScale, DrawUtils::ScaleAlpha(bgPanelCol, alphaMul));
            DrawUtils::DrawRoundedBorder(pDevice, bx, by, badgeW, badgeH, 3.0f * uiScale, 1.0f * uiScale, DrawUtils::ScaleAlpha(borderCol, alphaMul));
            RECT rcLang = { static_cast<LONG>(bx), static_cast<LONG>(by), static_cast<LONG>(bx + badgeW), static_cast<LONG>(by + badgeH) };
            pSmallFont->DrawTextA(nullptr, lang.c_str(), -1, &rcLang, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, DrawUtils::ScaleAlpha(mutedCol, alphaMul));
            rightReserved += badgeW + 6.0f * uiScale;
        }

        outClearRect = {};
        if (!st.text.empty())
        {
            const float clrW = 20.0f * uiScale;
            outClearRect = { box.x + box.w - rightReserved - clrW, box.y + 4.0f * uiScale, clrW, box.h - 8.0f * uiScale };
            const bool clrHov = outClearRect.Contains(mouseX, mouseY);
            DrawUtils::DrawIconCross(pDevice, outClearRect.x + clrW * 0.5f, box.y + box.h * 0.5f, 3.8f * uiScale, 1.4f * uiScale,
                                     DrawUtils::ScaleAlpha(clrHov ? textCol : mutedCol, alphaMul));
            rightReserved += clrW + 4.0f * uiScale;
        }

        const float textPadL = 12.0f * uiScale;
        const float viewX = box.x + textPadL;
        const float viewW = (std::max)(20.0f, box.w - textPadL - rightReserved);

        const std::string disp = st.GetDisplayString();
        const float caretPx = MeasureTextWidthRaw(pFont, disp.c_str(), st.caret);

        if (caretPx - st.scrollX > viewW - 4.0f * uiScale)
            st.scrollX = caretPx - viewW + 6.0f * uiScale;
        if (caretPx - st.scrollX < 0.0f)
            st.scrollX = (std::max)(0.0f, caretPx - 6.0f * uiScale);
        const float totalW = MeasureTextWidthRaw(pFont, disp.c_str(), static_cast<int>(disp.size()));
        if (totalW <= viewW)
            st.scrollX = 0.0f;

        RECT scissor = {
            static_cast<LONG>(viewX),
            static_cast<LONG>(box.y + 2.0f),
            static_cast<LONG>(viewX + viewW),
            static_cast<LONG>(box.y + box.h - 2.0f)
        };
        pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        pDevice->SetScissorRect(&scissor);

        if (st.HasSelection() && st.focused)
        {
            int a = 0, b = 0;
            st.GetSelectionRange(a, b);
            const float x1 = viewX - st.scrollX + MeasureTextWidthRaw(pFont, disp.c_str(), a);
            const float x2 = viewX - st.scrollX + MeasureTextWidthRaw(pFont, disp.c_str(), b);
            const DWORD selBg = DrawUtils::MakeColor(95, (accentCol >> 16) & 0xFF, (accentCol >> 8) & 0xFF, accentCol & 0xFF, alphaMul);
            DrawUtils::DrawFilledBox(pDevice, x1, box.y + 6.0f * uiScale, (std::max)(2.0f, x2 - x1), box.h - 12.0f * uiScale, selBg);
        }

        if (pFont)
        {
            if (disp.empty() && placeholder && placeholder[0])
            {
                RECT rcPh = { static_cast<LONG>(viewX), static_cast<LONG>(box.y), static_cast<LONG>(viewX + viewW), static_cast<LONG>(box.y + box.h) };
                pFont->DrawTextA(nullptr, placeholder, -1, &rcPh, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, DrawUtils::ScaleAlpha(mutedCol, alphaMul * 0.8f));
            }
            else if (!disp.empty())
            {
                RECT rcTxt = { static_cast<LONG>(viewX - st.scrollX), static_cast<LONG>(box.y), static_cast<LONG>(viewX - st.scrollX + totalW + 24.0f), static_cast<LONG>(box.y + box.h) };
                pFont->DrawTextA(nullptr, disp.c_str(), static_cast<int>(disp.size()), &rcTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, DrawUtils::ScaleAlpha(textCol, alphaMul));
            }
        }

        if (st.focused)
        {
            const DWORD elapsed = GetTickCount() - st.blinkResetTick;
            if ((elapsed % 1000) < 550)
            {
                const float cx = viewX - st.scrollX + caretPx;
                DrawUtils::DrawFilledBox(pDevice, cx, box.y + 7.0f * uiScale, 1.6f * uiScale, box.h - 14.0f * uiScale,
                                         DrawUtils::ScaleAlpha(textCol, alphaMul));
            }
        }

        pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    }

    int HitTestInputCaret(ID3DXFont* pFont, const TextInputState& st, const RectF& box, float mouseX, float uiScale)
    {
        if (!pFont)
            return static_cast<int>(st.text.size());
        const std::string disp = st.GetDisplayString();
        const float relX = mouseX - (box.x + 12.0f * uiScale) + st.scrollX;
        if (relX <= 0.0f)
            return 0;

        int bestIdx = static_cast<int>(disp.size());
        float prevW = 0.0f;
        for (int i = 1; i <= static_cast<int>(disp.size()); ++i)
        {
            const float w = MeasureTextWidthRaw(pFont, disp.c_str(), i);
            if (relX < (prevW + w) * 0.5f)
            {
                bestIdx = i - 1;
                break;
            }
            prevW = w;
        }
        return bestIdx;
    }

    void SelectWordInInput(TextInputState& st, int pos)
    {
        const int n = static_cast<int>(st.text.size());
        pos = std::clamp(pos, 0, n);
        auto isWordChar = [](char c) {
            unsigned char u = static_cast<unsigned char>(c);
            return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '_' || u >= 0x80;
        };
        int l = pos, r = pos;
        while (l > 0 && isWordChar(st.text[static_cast<size_t>(l - 1)])) --l;
        while (r < n && isWordChar(st.text[static_cast<size_t>(r)])) ++r;
        st.selAnchor = l;
        st.caret = r;
        st.blinkResetTick = GetTickCount();
    }

    bool HandleInputKeyDown(TextInputState& st, WPARAM vk, bool ctrl, bool shift)
    {
        if (!st.focused)
            return false;

        const int len = static_cast<int>(st.text.size());
        auto moveCaret = [&](int nextPos) {
            nextPos = std::clamp(nextPos, 0, static_cast<int>(st.text.size()));
            st.caret = nextPos;
            if (!shift)
                st.selAnchor = nextPos;
            st.blinkResetTick = GetTickCount();
        };

        auto isWord = [](char c) {
            unsigned char u = static_cast<unsigned char>(c);
            return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '_' || u >= 0x80;
        };

        if (ctrl)
        {
            switch (vk)
            {
            case 'A':
                st.SelectAll();
                return true;
            case 'C':
                if (!st.isPassword && st.HasSelection())
                {
                    int a = 0, b = 0;
                    st.GetSelectionRange(a, b);
                    CopyToClipboard(st.text.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)));
                }
                return true;
            case 'X':
                if (!st.isPassword && st.HasSelection())
                {
                    int a = 0, b = 0;
                    st.GetSelectionRange(a, b);
                    CopyToClipboard(st.text.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)));
                    st.DeleteSelection();
                    st.blinkResetTick = GetTickCount();
                }
                return true;
            case 'V':
                {
                    std::string clip = ReadFromClipboard();
                    if (!clip.empty())
                    {
                        st.DeleteSelection();
                        const int room = st.maxBytes - static_cast<int>(st.text.size());
                        if (room > 0)
                        {
                            if (static_cast<int>(clip.size()) > room)
                                clip.resize(static_cast<size_t>(room));
                            st.text.insert(static_cast<size_t>(st.caret), clip);
                            st.caret += static_cast<int>(clip.size());
                            st.selAnchor = st.caret;
                            st.blinkResetTick = GetTickCount();
                        }
                    }
                    return true;
                }
            case VK_LEFT:
                {
                    int p = st.caret;
                    while (p > 0 && !isWord(st.text[static_cast<size_t>(p - 1)])) --p;
                    while (p > 0 && isWord(st.text[static_cast<size_t>(p - 1)])) --p;
                    moveCaret(p);
                    return true;
                }
            case VK_RIGHT:
                {
                    int p = st.caret;
                    while (p < len && isWord(st.text[static_cast<size_t>(p)])) ++p;
                    while (p < len && !isWord(st.text[static_cast<size_t>(p)])) ++p;
                    moveCaret(p);
                    return true;
                }
            case VK_BACK:
                if (st.HasSelection())
                {
                    st.DeleteSelection();
                }
                else if (st.caret > 0)
                {
                    int p = st.caret;
                    while (p > 0 && !isWord(st.text[static_cast<size_t>(p - 1)])) --p;
                    while (p > 0 && isWord(st.text[static_cast<size_t>(p - 1)])) --p;
                    st.text.erase(static_cast<size_t>(p), static_cast<size_t>(st.caret - p));
                    st.caret = p;
                    st.selAnchor = p;
                }
                st.blinkResetTick = GetTickCount();
                return true;
            }
        }

        switch (vk)
        {
        case VK_LEFT:
            if (!shift && st.HasSelection())
            {
                int a = 0, b = 0;
                st.GetSelectionRange(a, b);
                moveCaret(a);
            }
            else
            {
                moveCaret(st.caret - 1);
            }
            return true;
        case VK_RIGHT:
            if (!shift && st.HasSelection())
            {
                int a = 0, b = 0;
                st.GetSelectionRange(a, b);
                moveCaret(b);
            }
            else
            {
                moveCaret(st.caret + 1);
            }
            return true;
        case VK_HOME:
            moveCaret(0);
            return true;
        case VK_END:
            moveCaret(len);
            return true;
        case VK_BACK:
            if (st.HasSelection())
            {
                st.DeleteSelection();
            }
            else if (st.caret > 0)
            {
                st.text.erase(static_cast<size_t>(st.caret - 1), 1);
                st.caret -= 1;
                st.selAnchor = st.caret;
            }
            st.blinkResetTick = GetTickCount();
            return true;
        case VK_DELETE:
            if (st.HasSelection())
            {
                st.DeleteSelection();
            }
            else if (st.caret < len)
            {
                st.text.erase(static_cast<size_t>(st.caret), 1);
            }
            st.blinkResetTick = GetTickCount();
            return true;
        default:
            return false;
        }
    }

    bool HandleInputChar(TextInputState& st, char ch)
    {
        if (!st.focused)
            return false;
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (uch < 0x20 || uch == 0x7F)
            return false;

        st.DeleteSelection();
        if (static_cast<int>(st.text.size()) < st.maxBytes)
        {
            st.text.insert(static_cast<size_t>(st.caret), 1, ch);
            st.caret += 1;
            st.selAnchor = st.caret;
            st.blinkResetTick = GetTickCount();
        }
        return true;
    }

    void ComputeMouseCoords(float screenW, float screenH, float& outX, float& outY)
    {
        POINT pt = { 0, 0 };
        GetCursorPos(&pt);
        HWND hWnd = RsGlobal.ps ? RsGlobal.ps->window : GetActiveWindow();
        if (hWnd)
            ScreenToClient(hWnd, &pt);
        RECT rc{};
        if (hWnd)
            GetClientRect(hWnd, &rc);
        const float cw = static_cast<float>(rc.right - rc.left);
        const float ch = static_cast<float>(rc.bottom - rc.top);
        const float sx = (cw > 0.0f) ? (screenW / cw) : 1.0f;
        const float sy = (ch > 0.0f) ? (screenH / ch) : 1.0f;
        outX = static_cast<float>(pt.x) * sx;
        outY = static_cast<float>(pt.y) * sy;
    }

    // Processes left-button clicks, double-clicks, drags and focus via GetAsyncKeyState so upstream WndProc hooks cannot swallow mouse actions.
    void HandleMouseInteractions(float mouseX, float mouseY, float uiScale, bool isListStyle)
    {
        HWND hWnd = RsGlobal.ps ? RsGlobal.ps->window : GetActiveWindow();
        const bool isForeground = (!hWnd || GetForegroundWindow() == hWnd);
        const bool lmbDown = isForeground && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
        const DWORD now = GetTickCount();
        const bool justOpened = (now - s_lastShowTick < 140);
        const bool lmbClicked = lmbDown && !s_lmbWasDown && !justOpened;
        const bool lmbReleased = !lmbDown && s_lmbWasDown;
        s_lmbWasDown = lmbDown;

        if (lmbReleased)
        {
            s_draggingWin = false;
            s_draggingScrollbar = false;
            s_mainInput.dragging = false;
            s_searchInput.dragging = false;
        }

        if (!lmbClicked)
            return;

        if (s_rcBtnCloseX.Contains(mouseX, mouseY))
        {
            SubmitDialog(0);
            return;
        }
        if (s_rcBtnGear.Contains(mouseX, mouseY))
        {
            SettingsMenu::Open();
            return;
        }
        if (s_rcBtnCopy.Contains(mouseX, mouseY))
        {
            CopyToClipboard(s_dialog.plainCopyText);
            s_copiedToastTick = now;
            return;
        }
        if (s_rcBtnSearch.Contains(mouseX, mouseY))
        {
            s_searchOpen = !s_searchOpen;
            if (!s_searchOpen)
            {
                s_searchInput.text.clear();
                s_searchInput.caret = 0;
                s_searchInput.selAnchor = 0;
                s_searchInput.focused = false;
                ApplySearchFilter(true);
            }
            else
            {
                s_searchInput.focused = true;
            }
            s_layoutDirty = true;
            return;
        }
        if (s_rcHeader.Contains(mouseX, mouseY))
        {
            s_draggingWin = true;
            s_dragOffX = mouseX - s_winX;
            s_dragOffY = mouseY - s_winY;
            return;
        }
        if (s_rcBtn1.Contains(mouseX, mouseY))
        {
            SubmitDialog(1);
            return;
        }
        if (s_rcBtn2.Contains(mouseX, mouseY))
        {
            SubmitDialog(0);
            return;
        }

        if (s_autoLoginCheckVisible && s_rcAutoLoginCheck.Contains(mouseX, mouseY))
        {
            s_autoLoginCheckChecked = !s_autoLoginCheckChecked;
            s_mainInput.focused = true;
            s_searchInput.focused = false;
            return;
        }

        if (s_rcInputBox.Contains(mouseX, mouseY))
        {
            s_mainInput.focused = true;
            s_searchInput.focused = false;
            if (s_rcInputEye.Contains(mouseX, mouseY))
            {
                s_mainInput.revealPassword = !s_mainInput.revealPassword;
                return;
            }
            if (s_rcInputClear.Contains(mouseX, mouseY))
            {
                s_mainInput.Reset("", false, 128, s_mainInput.isPassword);
                s_mainInput.focused = true;
                return;
            }
            const int hit = HitTestInputCaret(s_pBodyFont, s_mainInput, s_rcInputBox, mouseX, uiScale);
            if (now - s_lastMainInputClickTick < 320 && fabsf(mouseX - s_lastMainInputClickX) < 5.0f)
            {
                SelectWordInInput(s_mainInput, hit);
            }
            else
            {
                s_mainInput.caret = hit;
                if ((GetKeyState(VK_SHIFT) & 0x8000) == 0)
                    s_mainInput.selAnchor = hit;
                s_mainInput.dragging = true;
            }
            s_lastMainInputClickTick = now;
            s_lastMainInputClickX = mouseX;
            s_mainInput.blinkResetTick = now;
            return;
        }

        if (s_rcSearchBox.Contains(mouseX, mouseY))
        {
            s_searchInput.focused = true;
            s_mainInput.focused = false;
            if (s_rcSearchClear.Contains(mouseX, mouseY))
            {
                s_searchInput.Reset("", false, 64, false);
                s_searchInput.focused = true;
                ApplySearchFilter(true);
                return;
            }
            const int hit = HitTestInputCaret(s_pBodyFont, s_searchInput, s_rcSearchBox, mouseX, uiScale);
            s_searchInput.caret = hit;
            if ((GetKeyState(VK_SHIFT) & 0x8000) == 0)
                s_searchInput.selAnchor = hit;
            s_searchInput.dragging = true;
            s_searchInput.blinkResetTick = now;
            return;
        }

        if (s_rcScrollThumb.Contains(mouseX, mouseY))
        {
            s_draggingScrollbar = true;
            s_scrollDragOffsetY = mouseY - s_rcScrollThumb.y;
            return;
        }
        if (s_rcScrollTrack.Contains(mouseX, mouseY) && s_rcScrollTrack.h > s_rcScrollThumb.h && s_maxScrollY > 0.0f)
        {
            const float pct = std::clamp((mouseY - s_rcScrollTrack.y - s_rcScrollThumb.h * 0.5f) / (s_rcScrollTrack.h - s_rcScrollThumb.h), 0.0f, 1.0f);
            s_targetScrollY = pct * s_maxScrollY;
            s_scrollY = s_targetScrollY;
            s_draggingScrollbar = true;
            s_scrollDragOffsetY = s_rcScrollThumb.h * 0.5f;
            return;
        }

        if (isListStyle && s_rcBodyViewport.Contains(mouseX, mouseY) && !s_filteredRows.empty() && s_rowStepPx > 1.0f)
        {
            s_searchInput.focused = false;
            const float relY = mouseY - s_rcBodyViewport.y + s_scrollY;
            const int vIdx = (relY >= 0.0f) ? static_cast<int>(relY / s_rowStepPx) : -1;
            const float inCardY = relY - static_cast<float>(vIdx) * s_rowStepPx;
            if (vIdx >= 0 && vIdx < static_cast<int>(s_filteredRows.size()) && inCardY <= s_rowStepPx)
            {
                const int clickedOrig = s_dialog.rows[s_filteredRows[vIdx]].originalIndex;
                const bool isDbl = (clickedOrig == s_lastClickedRowOriginal) && (now - s_lastRowClickTick < 350);
                s_selectedOriginalIndex = clickedOrig;
                s_lastClickedRowOriginal = clickedOrig;
                s_lastRowClickTick = now;

                if (isDbl)
                    SubmitDialog(1);
            }
            return;
        }

        if (s_searchInput.focused)
            s_searchInput.focused = false;
    }
}

void DialogRenderer::LogDiagnostics(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    WriteDiagLogV(fmt, ap);
    va_end(ap);
}

void DialogRenderer::Initialize()
{
    s_hasDialog = false;
    s_layoutDirty = true;
}

void DialogRenderer::Shutdown()
{
    if (s_pBodyFont)  { s_pBodyFont->Release();  s_pBodyFont = nullptr; }
    if (s_pBoldFont)  { s_pBoldFont->Release();  s_pBoldFont = nullptr; }
    if (s_pSmallFont) { s_pSmallFont->Release(); s_pSmallFont = nullptr; }
    s_hasDialog = false;
    s_currentDialogPtr = nullptr;
}

void DialogRenderer::OnLostDevice()
{
    if (s_pBodyFont)  s_pBodyFont->OnLostDevice();
    if (s_pBoldFont)  s_pBoldFont->OnLostDevice();
    if (s_pSmallFont) s_pSmallFont->OnLostDevice();
}

void DialogRenderer::OnResetDevice()
{
    if (s_pBodyFont)  s_pBodyFont->OnResetDevice();
    if (s_pBoldFont)  s_pBoldFont->OnResetDevice();
    if (s_pSmallFont) s_pSmallFont->OnResetDevice();
    s_layoutDirty = true;
}

void DialogRenderer::SetOriginalCloseFn(FnDialogClose fn)
{
    s_origCloseFn = fn;
}

void DialogRenderer::InvalidateLayout()
{
    s_layoutDirty = true;
}

bool DialogRenderer::ShouldSuppressEscPause()
{
    return GetTickCount() < s_suppressEscUntilTick;
}

void DialogRenderer::OnDialogShow(void* pDialog, int id, int style, const char* szCaption,
                                  const char* szText, const char* szButton1, const char* szButton2)
{
    s_currentDialogPtr = pDialog;

    if (id < 0)
    {
        OnDialogHide();
        return;
    }

    s_dialog = DialogParser::Parse(id, style, szCaption, szText, szButton1, szButton2);
    WriteDiagLog("[Dialogs] OnDialogShow id=%d style=%d cap='%s' b1='%s' b2='%s' rows=%zu msgLines=%zu",
                 id, style, s_dialog.strippedCaption.c_str(), s_dialog.button1.c_str(),
                 s_dialog.button2.c_str(), s_dialog.rows.size(), s_dialog.msgLines.size());
    s_loggedFirstDraw = false;
    s_loggedOpaqueDraw = false;
    s_hasDialog = true;
    s_layoutDirty = true;
    s_draggingWin = false;
    s_draggingScrollbar = false;
    s_lmbWasDown = ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);

    const DWORD now = GetTickCount();
    s_openAnimTick = now;
    s_lastShowTick = now;
    s_scrollY = 0.0f;
    s_targetScrollY = 0.0f;
    s_maxScrollY = 0.0f;
    s_selectedOriginalIndex = s_dialog.rows.empty() ? -1 : s_dialog.rows[0].originalIndex;

    const bool isInput = (s_dialog.style == SampDialogStyle::Input || s_dialog.style == SampDialogStyle::Password);
    const bool isPassword = (s_dialog.style == SampDialogStyle::Password);
    const bool isList = (s_dialog.style == SampDialogStyle::List ||
                         s_dialog.style == SampDialogStyle::TabList ||
                         s_dialog.style == SampDialogStyle::TabListHeaders);

    std::string initialInput;
    if (Config::GetSaveDialogData() && !isPassword)
    {
        SavedDialogData saved;
        const uint64_t key = Config::MakeDialogKey(id, s_dialog.strippedCaption);
        if (Config::TryGetSavedDialogData(key, saved))
        {
            if (isInput)
            {
                initialInput = saved.inputText;
            }
            else if (isList && !s_dialog.rows.empty())
            {
                const int clamped = std::clamp(saved.selectedIndex, 0, static_cast<int>(s_dialog.rows.size()) - 1);
                s_selectedOriginalIndex = s_dialog.rows[clamped].originalIndex;
                s_scrollY = (std::max)(0.0f, saved.scrollY);
                s_targetScrollY = s_scrollY;
            }
        }
    }

    s_mainInput.Reset(initialInput, !initialInput.empty(), 128, isPassword);
    s_mainInput.focused = isInput;

    // Optional AutoLogin.asi opt-in checkbox ("Remember password" / "Tine minte parola").
    // Completely safe when AutoLogin.asi is not installed (no checkbox shown).
    s_autoLoginCheckDialogId = -1;
    s_autoLoginCheckVisible  = false;
    s_autoLoginCheckChecked  = false;
    s_autoLoginCheckIsUpdate = false;
    if (isInput && Config::GetEnabled())
    {
        if (HMODULE hAutoLogin = GetModuleHandleA("AutoLogin.asi"))
        {
            using FnQueryCheck = bool(__cdecl*)(int, int, const char*, const char*, const char*, bool*);
            if (auto pQuery = reinterpret_cast<FnQueryCheck>(GetProcAddress(hAutoLogin, "Moduri_AutoLogin_QueryDialogCheckbox")))
            {
                bool isUpdate = false;
                if (pQuery(id, style, szCaption, szText, szButton1, &isUpdate))
                {
                    s_autoLoginCheckDialogId = id;
                    s_autoLoginCheckVisible  = true;
                    s_autoLoginCheckChecked  = false; // Always opt-in (unchecked by default)
                    s_autoLoginCheckIsUpdate = isUpdate;
                }
            }
        }
    }

    s_searchInput.Reset("", false, 64, false);
    const int sm = Config::GetSearchMode();
    s_searchOpen = isList && ((sm == 2) || (sm == 1 && s_dialog.rows.size() >= 12));
    s_searchInput.focused = false;

    if (isList)
        ApplySearchFilter(true);
}

void DialogRenderer::OnDialogClose(void* pDialog, char /*button*/)
{
    if (!s_hasDialog || s_closingFromDetour)
        return;

    s_closingFromDetour = true;

    if (Config::GetEnabled() && pDialog)
    {
        if (s_dialog.style == SampDialogStyle::Input || s_dialog.style == SampDialogStyle::Password)
        {
            SampUtils::SetEditboxText(pDialog, s_mainInput.text.c_str());
        }
        else if (s_dialog.style == SampDialogStyle::List ||
                 s_dialog.style == SampDialogStyle::TabList ||
                 s_dialog.style == SampDialogStyle::TabListHeaders)
        {
            const int idxToSend = (s_selectedOriginalIndex >= 0) ? s_selectedOriginalIndex : 0;
            SampUtils::SetListboxSelectedIndex(pDialog, idxToSend);
        }

        if (Config::GetSaveDialogData() && s_dialog.style != SampDialogStyle::Password)
        {
            SavedDialogData entry;
            entry.selectedIndex = (s_selectedOriginalIndex >= 0) ? s_selectedOriginalIndex : 0;
            entry.scrollY = s_targetScrollY;
            entry.inputText = s_mainInput.text;
            const uint64_t key = Config::MakeDialogKey(s_dialog.id, s_dialog.strippedCaption);
            Config::SaveDialogDataEntry(key, entry);
        }
    }

    s_hasDialog = false;
    s_draggingWin = false;
    s_draggingScrollbar = false;
    s_mainInput.focused = false;
    s_searchInput.focused = false;
    s_closingFromDetour = false;
}

void DialogRenderer::OnDialogHide()
{
    s_hasDialog = false;
    s_draggingWin = false;
    s_draggingScrollbar = false;
    s_mainInput.focused = false;
    s_searchInput.focused = false;
    s_autoLoginCheckDialogId = -1;
    s_autoLoginCheckVisible  = false;
    s_autoLoginCheckChecked  = false;
    s_autoLoginCheckIsUpdate = false;
}

bool DialogRenderer::ShouldSuppressStockDialog()
{
    if (!Config::GetEnabled() || !s_hasDialog)
        return false;
    if (!SampUtils::IsDialogActive())
        return false;
    if (SampUtils::IsChatInputOpen() || SampUtils::IsScoreboardOpen())
        return false;
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive)
        return false;
    return true;
}

bool DialogRenderer::IsCustomDialogVisible()
{
    return ShouldSuppressStockDialog() && !SettingsMenu::IsOpen();
}

bool DialogRenderer::Render()
{
    if (!Config::GetEnabled() || !s_hasDialog)
        return false;
    if (!SampUtils::IsDialogActive())
    {
        s_hasDialog = false;
        return false;
    }
    if (SampUtils::IsChatInputOpen() || SampUtils::IsScoreboardOpen())
        return false;
    if (CTimer::m_UserPause || FrontEndMenuManager.m_bMenuActive)
        return false;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    if (!pDevice)
        return false;

    // Match vanilla SA-MP dialog input lock (CURSOR_LOCKCAMANDCONTROL = 2) without setting
    // CPad::DisablePlayerControls, which makes GTA's vehicle physics slam the brakes when driving.
    if (!SettingsMenu::IsOpen())
    {
        SampUtils::SetCursorMode(2, false);
        CPad::NewMouseControllerState.x = 0.0f;
        CPad::NewMouseControllerState.y = 0.0f;
        CPad::NewMouseControllerState.z = 0.0f;
        CPad::NewMouseControllerState.lmb = 0;
        CPad::NewMouseControllerState.rmb = 0;
        CPad::ClearMouseHistory();
    }

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = (RsGlobal.maximumWidth > 0) ? static_cast<float>(RsGlobal.maximumWidth) : static_cast<float>(vp.Width);
    const float screenH = (RsGlobal.maximumHeight > 0) ? static_cast<float>(RsGlobal.maximumHeight) : static_cast<float>(vp.Height);
    const float uiScale = std::clamp(screenH / 1080.0f, 0.72f, 2.2f);

    EnsureFonts(pDevice, uiScale);

    if (s_layoutDirty ||
        s_lastFontSize != Config::GetFontSize() ||
        s_lastThemeStyle != Config::GetThemeStyle() ||
        fabsf(s_lastScreenW - screenW) > 1.0f ||
        fabsf(s_lastScreenH - screenH) > 1.0f)
    {
        RebuildLayout(pDevice, screenW, screenH, uiScale);
    }

    // Smooth animation progress
    float animT = 1.0f;
    if (Config::GetAnimations())
    {
        const float elapsed = static_cast<float>(GetTickCount() - s_openAnimTick) / 115.0f;
        if (elapsed < 1.0f)
        {
            const float inv = 1.0f - std::clamp(elapsed, 0.0f, 1.0f);
            animT = (std::max)(0.05f, 1.0f - inv * inv * inv); // ease-out cubic
        }
    }

    // Smooth scroll interpolation
    s_scrollY += (s_targetScrollY - s_scrollY) * 0.35f;
    if (fabsf(s_targetScrollY - s_scrollY) < 0.3f)
        s_scrollY = s_targetScrollY;

    float mouseX = -1000.0f, mouseY = -1000.0f;
    if (!SettingsMenu::IsOpen())
        ComputeMouseCoords(screenW, screenH, mouseX, mouseY);

    if (s_draggingWin)
    {
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0 || SettingsMenu::IsOpen())
        {
            s_draggingWin = false;
        }
        else
        {
            s_winX = std::clamp(mouseX - s_dragOffX, 8.0f, (std::max)(8.0f, screenW - s_winW - 8.0f));
            s_winY = std::clamp(mouseY - s_dragOffY, 8.0f, (std::max)(8.0f, screenH - s_winH - 8.0f));
            s_savedCustomX = s_winX;
            s_savedCustomY = s_winY;
            s_hasCustomPos = true;
        }
    }

    if (s_draggingScrollbar)
    {
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0 || SettingsMenu::IsOpen())
        {
            s_draggingScrollbar = false;
        }
        else if (s_rcScrollTrack.h > s_rcScrollThumb.h && s_maxScrollY > 0.0f)
        {
            const float trackUsable = s_rcScrollTrack.h - s_rcScrollThumb.h;
            const float pct = std::clamp((mouseY - s_scrollDragOffsetY - s_rcScrollTrack.y) / trackUsable, 0.0f, 1.0f);
            s_targetScrollY = pct * s_maxScrollY;
            s_scrollY = s_targetScrollY;
        }
    }

    if (s_mainInput.dragging)
    {
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
            s_mainInput.dragging = false;
        else
            s_mainInput.caret = HitTestInputCaret(s_pBodyFont, s_mainInput, s_rcInputBox, mouseX, uiScale);
    }

    if (s_searchInput.dragging)
    {
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0)
            s_searchInput.dragging = false;
        else
            s_searchInput.caret = HitTestInputCaret(s_pBodyFont, s_searchInput, s_rcSearchBox, mouseX, uiScale);
    }

    IDirect3DStateBlock9* pStateBlock = nullptr;
    if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &pStateBlock)) || !pStateBlock)
        return false;
    pStateBlock->Capture();

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    D3DVIEWPORT9 screenVp = { 0, 0, static_cast<DWORD>(screenW), static_cast<DWORD>(screenH), 0.0f, 1.0f };
    pDevice->SetViewport(&screenVp);
    DrawUtils::Setup2DRenderState(pDevice);

    // Colors matching /mods Dark OLED SettingsMenu
    const int theme = Config::GetThemeStyle();
    const DialogMetrics m = ComputeDialogMetrics(theme, static_cast<float>(s_loadedFontHeight), uiScale);
    const float baseThemeOpacity = (theme == 1) ? 0.80f : 1.0f;
    const float winOpacity = (static_cast<float>(Config::GetOpacity()) / 100.0f) * baseThemeOpacity * animT;
    const float fgAlpha = animT;

    int accR = 139, accG = 92, accB = 246;
    Config::GetAccentColor(accR, accG, accB);
    const DWORD colAccent = D3DCOLOR_ARGB(255, accR, accG, accB);
    const DWORD colBg = DrawUtils::MakeColor(255, 11, 11, 18, winOpacity);
    const DWORD colPanel = DrawUtils::MakeColor(255, 14, 14, 22, (std::min)(1.0f, winOpacity + 0.03f));
    const DWORD colRowSel = DrawUtils::MakeColor(255, 21, 21, 29, fgAlpha);
    const DWORD colRowSelHover = DrawUtils::MakeColor(255, 28, 28, 39, fgAlpha);
    const DWORD colRowHov = DrawUtils::MakeColor(255, 12, 12, 19, fgAlpha);
    const DWORD colRowAct = DrawUtils::MakeColor(255, 17, 17, 25, fgAlpha);
    const DWORD colBorder = DrawUtils::MakeColor(255, 35, 35, 47, fgAlpha);
    const DWORD colBorHover = DrawUtils::MakeColor(255, 52, 54, 74, fgAlpha);
    const DWORD colLine = DrawUtils::MakeColor(255, 35, 35, 43, fgAlpha);
    const DWORD colBtn = DrawUtils::MakeColor(255, 5, 5, 9, fgAlpha);
    const DWORD colBtnHover = DrawUtils::MakeColor(255, 21, 21, 31, fgAlpha);
    const DWORD colBtnAct = DrawUtils::MakeColor(255, 26, 26, 38, fgAlpha);
    const DWORD colText = D3DCOLOR_ARGB(255, 232, 232, 240);
    const DWORD colText2 = D3DCOLOR_ARGB(255, 197, 203, 218);
    const DWORD colMuted = D3DCOLOR_ARGB(255, 154, 154, 176);

    HWND hGameWnd = RsGlobal.ps ? RsGlobal.ps->window : GetActiveWindow();
    const bool isFgWnd = (!hGameWnd || GetForegroundWindow() == hGameWnd);
    const bool lmbDownNow = !SettingsMenu::IsOpen() && isFgWnd && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);

    // Optional backdrop dim
    const int dimPct = Config::GetBackdropDim();
    if (dimPct > 0)
    {
        const int dimA = static_cast<int>((static_cast<float>(dimPct) / 100.0f) * 255.0f * animT);
        DrawUtils::DrawFilledBox(pDevice, 0.0f, 0.0f, screenW, screenH, D3DCOLOR_ARGB(dimA, 4, 4, 8));
    }

    const float slideOffsetY = (1.0f - animT) * 10.0f * uiScale;
    const float wx = s_winX;
    const float wy = s_winY + slideOffsetY;
    const float padX = m.padX;
    const float headerH = m.headerH;
    const float footerH = m.footerH;

    // Base dark background (strictly bounded inside the window, no outer offset texture)
    DrawUtils::DrawRoundedRect(pDevice, wx, wy, s_winW, s_winH, m.radWin,
                               DrawUtils::MakeColor(255, 0, 0, 0, winOpacity));
    DrawUtils::DrawRoundedRect(pDevice, wx, wy, s_winW, s_winH, m.radWin, colBg);
    DrawUtils::DrawFilledBox(pDevice, wx + padX, wy + headerH - 1.0f, s_winW - padX * 2.0f, 1.0f, colLine);

    // Header buttons (right to left): Close X, Gear Settings, Search (lists), Copy (msgbox)
    const float iconBtnSz = 28.0f * uiScale;
    const float iconGap = 6.0f * uiScale;
    float curIconRight = wx + s_winW - 10.0f * uiScale;
    const float iconY = wy + (headerH - iconBtnSz) * 0.5f;

    s_rcBtnCloseX = { curIconRight - iconBtnSz, iconY, iconBtnSz, iconBtnSz };
    curIconRight -= iconBtnSz + iconGap;
    {
        const bool hov = s_rcBtnCloseX.Contains(mouseX, mouseY);
        if (hov)
            DrawUtils::DrawRoundedRect(pDevice, s_rcBtnCloseX.x, s_rcBtnCloseX.y, iconBtnSz, iconBtnSz, m.radCtrl, colBtnHover);
        DrawUtils::DrawIconCross(pDevice, s_rcBtnCloseX.x + iconBtnSz * 0.5f, s_rcBtnCloseX.y + iconBtnSz * 0.5f,
                                 5.5f * uiScale, 1.6f * uiScale, DrawUtils::ScaleAlpha(hov ? 0xFFFFFFFF : colMuted, fgAlpha));
    }

    s_rcBtnGear = { curIconRight - iconBtnSz, iconY, iconBtnSz, iconBtnSz };
    curIconRight -= iconBtnSz + iconGap;
    {
        const bool hov = s_rcBtnGear.Contains(mouseX, mouseY);
        if (hov)
            DrawUtils::DrawRoundedRect(pDevice, s_rcBtnGear.x, s_rcBtnGear.y, iconBtnSz, iconBtnSz, m.radCtrl, colBtnHover);
        DrawUtils::DrawIconGear(pDevice, s_rcBtnGear.x + iconBtnSz * 0.5f, s_rcBtnGear.y + iconBtnSz * 0.5f,
                                0.85f * uiScale, DrawUtils::ScaleAlpha(hov ? colText : colMuted, fgAlpha));
    }

    const bool isListStyle = (s_dialog.style == SampDialogStyle::List ||
                              s_dialog.style == SampDialogStyle::TabList ||
                              s_dialog.style == SampDialogStyle::TabListHeaders);
    s_rcBtnSearch = {};
    if (isListStyle && Config::GetSearchMode() != 3)
    {
        s_rcBtnSearch = { curIconRight - iconBtnSz, iconY, iconBtnSz, iconBtnSz };
        curIconRight -= iconBtnSz + iconGap;
        const bool hov = s_rcBtnSearch.Contains(mouseX, mouseY);
        if (hov || s_searchOpen)
        {
            DrawUtils::DrawRoundedRect(pDevice, s_rcBtnSearch.x, s_rcBtnSearch.y, iconBtnSz, iconBtnSz, m.radCtrl,
                                       s_searchOpen ? colRowSel : colBtnHover);
            if (s_searchOpen)
                DrawUtils::DrawRoundedBorder(pDevice, s_rcBtnSearch.x, s_rcBtnSearch.y, iconBtnSz, iconBtnSz, m.radCtrl, 1.0f * uiScale, colBorHover);
        }
        DrawUtils::DrawIconSearch(pDevice, s_rcBtnSearch.x + iconBtnSz * 0.5f, s_rcBtnSearch.y + iconBtnSz * 0.5f,
                                  0.92f * uiScale, DrawUtils::ScaleAlpha((hov || s_searchOpen) ? colText : colMuted, fgAlpha));
    }

    s_rcBtnCopy = {};
    if (s_dialog.style == SampDialogStyle::MsgBox && !s_dialog.plainCopyText.empty())
    {
        s_rcBtnCopy = { curIconRight - iconBtnSz, iconY, iconBtnSz, iconBtnSz };
        curIconRight -= iconBtnSz + iconGap;
        const bool hov = s_rcBtnCopy.Contains(mouseX, mouseY);
        if (hov)
            DrawUtils::DrawRoundedRect(pDevice, s_rcBtnCopy.x, s_rcBtnCopy.y, iconBtnSz, iconBtnSz, m.radCtrl, colBtnHover);
        DrawUtils::DrawIconCopy(pDevice, s_rcBtnCopy.x + iconBtnSz * 0.5f, s_rcBtnCopy.y + iconBtnSz * 0.5f,
                                0.90f * uiScale, DrawUtils::ScaleAlpha(hov ? colText : colMuted, fgAlpha));
    }

    s_rcHeader = { wx, wy, curIconRight - wx, headerH };

    // Header title + optional #ID badge
    float titleMaxRight = curIconRight - 8.0f * uiScale;
    if (Config::GetShowDialogId() && s_pSmallFont)
    {
        char idBuf[20];
        sprintf_s(idBuf, "#%d", s_dialog.id);
        const float idW = MeasureTextWidthRaw(s_pSmallFont, idBuf, static_cast<int>(strlen(idBuf))) + 14.0f * uiScale;
        const float idH = 20.0f * uiScale;
        const float idX = titleMaxRight - idW;
        const float idY = wy + (headerH - idH) * 0.5f;
        DrawUtils::DrawRoundedRect(pDevice, idX, idY, idW, idH, 4.0f * uiScale, DrawUtils::ScaleAlpha(colBtn, fgAlpha));
        DrawUtils::DrawRoundedBorder(pDevice, idX, idY, idW, idH, 4.0f * uiScale, 1.0f * uiScale, colBorder);
        RECT rcId = { static_cast<LONG>(idX), static_cast<LONG>(idY), static_cast<LONG>(idX + idW), static_cast<LONG>(idY + idH) };
        s_pSmallFont->DrawTextA(nullptr, idBuf, -1, &rcId, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, DrawUtils::ScaleAlpha(colMuted, fgAlpha));
        titleMaxRight = idX - 8.0f * uiScale;
    }

    DrawSpans(s_pBoldFont ? s_pBoldFont : s_pBodyFont, s_dialog.captionSpans,
              wx + padX, wy, headerH, colText, fgAlpha, titleMaxRight);

    // Body area coordinates
    float curY = wy + headerH + padX * 0.55f;
    const float bodyBottom = wy + s_winH - footerH - padX * 0.45f;
    const float contentX = wx + padX;
    const float contentW = s_winW - padX * 2.0f;

    s_rcInputBox = {};
    s_rcInputClear = {};
    s_rcInputEye = {};
    s_rcAutoLoginCheck = {};
    s_rcSearchBox = {};
    s_rcSearchClear = {};
    s_rcBodyViewport = {};
    s_rcScrollTrack = {};
    s_rcScrollThumb = {};

    const bool ro = false;

    if (!isListStyle)
    {
        const bool isInput = (s_dialog.style == SampDialogStyle::Input || s_dialog.style == SampDialogStyle::Password);
        const float checkBlockH = (isInput && s_autoLoginCheckVisible) ? (34.0f * uiScale) : 0.0f;
        const float inputBlockH = isInput ? (m.inputH + checkBlockH + (s_msgVisualLines.empty() ? 0.0f : 12.0f * uiScale)) : 0.0f;
        const float msgAreaH = (std::max)(0.0f, bodyBottom - curY - inputBlockH);

        if (msgAreaH > 2.0f && !s_msgVisualLines.empty())
        {
            const float scrollW = 8.0f * uiScale;
            const float msgLineH = static_cast<float>(s_loadedFontHeight) + 5.0f * uiScale;
            const float totalContentH = static_cast<float>(s_msgVisualLines.size()) * msgLineH + 12.0f * uiScale;

            DrawUtils::DrawRoundedRect(pDevice, contentX, curY, contentW, msgAreaH, m.radCtrl, colPanel);
            DrawUtils::DrawRoundedBorder(pDevice, contentX, curY, contentW, msgAreaH, m.radCtrl, 1.0f * uiScale, colBorder);

            s_maxScrollY = (std::max)(0.0f, totalContentH - msgAreaH);
            s_scrollY = std::clamp(s_scrollY, 0.0f, s_maxScrollY);
            s_targetScrollY = std::clamp(s_targetScrollY, 0.0f, s_maxScrollY);

            const bool hasScroll = (s_maxScrollY > 0.5f);
            const float textAreaW = contentW - (hasScroll ? (scrollW + 10.0f * uiScale) : 0.0f);
            s_rcBodyViewport = { contentX, curY, contentW, msgAreaH };

            RECT scissor = {
                static_cast<LONG>(contentX + 2.0f),
                static_cast<LONG>(curY + 2.0f),
                static_cast<LONG>(contentX + textAreaW - 2.0f),
                static_cast<LONG>(curY + msgAreaH - 2.0f)
            };
            pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
            pDevice->SetScissorRect(&scissor);

            const float startTextX = contentX + 12.0f * uiScale;
            const float startTextY = curY + 6.0f * uiScale - s_scrollY;
            const int firstLine = (std::max)(0, static_cast<int>(floorf((s_scrollY - 6.0f * uiScale) / msgLineH)));
            const int lastLine = (std::min)(static_cast<int>(s_msgVisualLines.size()) - 1,
                                            static_cast<int>(ceilf((s_scrollY + msgAreaH) / msgLineH)) + 1);

            for (int i = firstLine; i <= lastLine; ++i)
            {
                const auto& line = s_msgVisualLines[i];
                if (line.isEmpty)
                    continue;
                const float ly = startTextY + static_cast<float>(i) * msgLineH;
                if (line.hasTabs && !s_msgTabColWidths.empty())
                {
                    float tx = startTextX;
                    for (size_t c = 0; c < line.cells.size(); ++c)
                    {
                        const float cw = (c < s_msgTabColWidths.size()) ? s_msgTabColWidths[c] : 100.0f * uiScale;
                        DrawSpans(s_pBodyFont, line.cells[c], tx, ly, msgLineH, colText2, fgAlpha);
                        tx += cw;
                    }
                }
                else if (!line.cells.empty())
                {
                    DrawSpans(s_pBodyFont, line.cells[0], startTextX, ly, msgLineH, colText2, fgAlpha);
                }
            }

            pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);

            if (hasScroll)
            {
                const float trackX = contentX + contentW - scrollW - 4.0f * uiScale;
                const float trackY = curY + 6.0f * uiScale;
                const float trackH = msgAreaH - 12.0f * uiScale;
                s_rcScrollTrack = { trackX, trackY, scrollW, trackH };
                const float thumbH = (std::max)(26.0f * uiScale, trackH * (msgAreaH / totalContentH));
                const float thumbY = trackY + (s_scrollY / s_maxScrollY) * (trackH - thumbH);
                s_rcScrollThumb = { trackX, thumbY, scrollW, thumbH };

                DrawUtils::DrawRoundedRect(pDevice, trackX, trackY, scrollW, trackH, scrollW * 0.5f, DrawUtils::ScaleAlpha(colBtn, fgAlpha));
                const bool thumbHov = s_rcScrollThumb.Contains(mouseX, mouseY) || s_draggingScrollbar;
                const DWORD thumbCol = thumbHov ? DrawUtils::MakeColor(255, 78, 78, 122, fgAlpha) : DrawUtils::MakeColor(255, 59, 59, 94, fgAlpha);
                DrawUtils::DrawRoundedRect(pDevice, trackX, thumbY, scrollW, thumbH, scrollW * 0.5f, thumbCol);
            }

            curY += msgAreaH + 12.0f * uiScale;
        }

        if (isInput)
        {
            s_rcInputBox = { contentX, curY, contentW, m.inputH };
            const char* ph = (s_dialog.style == SampDialogStyle::Password)
                                 ? (ro ? "Introdu parola..." : "Enter password...")
                                 : (ro ? "Scrie aici..." : "Type your response...");
            RectF dummyEye{};
            DrawTextInputWidget(pDevice, s_pBodyFont, s_pSmallFont, s_mainInput, s_rcInputBox, ph,
                                s_rcInputClear, s_rcInputEye, Config::GetShowInputLang(),
                                mouseX, mouseY, uiScale, fgAlpha, colAccent, colPanel, colBorder, colText, colMuted);
            (void)dummyEye;

            if (s_autoLoginCheckVisible)
            {
                const bool uiRo = ModuriNav::Romanian();
                const float chkY = curY + m.inputH + 10.0f * uiScale;
                const float chkRowH = 24.0f * uiScale;
                const float boxSz = 18.0f * uiScale;
                const float boxX = contentX;
                const float boxY = chkY + (chkRowH - boxSz) * 0.5f;

                const char* lbl = s_autoLoginCheckIsUpdate
                    ? (uiRo ? "Actualizeaza parola salvata" : "Update saved password")
                    : (uiRo ? "Tine minte parola" : "Remember password");
                ID3DXFont* chkFont = s_pSmallFont ? s_pSmallFont : s_pBodyFont;
                const float lblW = MeasureTextWidthRaw(chkFont, lbl, static_cast<int>(strlen(lbl)));
                const float hitW = (std::min)(contentW, boxSz + 10.0f * uiScale + lblW + 8.0f * uiScale);
                s_rcAutoLoginCheck = { contentX, chkY - 2.0f * uiScale, hitW, chkRowH + 4.0f * uiScale };

                const bool chkHov = s_rcAutoLoginCheck.Contains(mouseX, mouseY);
                const DWORD boxFill = s_autoLoginCheckChecked
                    ? DrawUtils::ScaleAlpha(colAccent, fgAlpha)
                    : DrawUtils::ScaleAlpha(chkHov ? DrawUtils::LightenColor(colPanel, 12) : colPanel, fgAlpha);
                const DWORD boxBorder = (s_autoLoginCheckChecked || chkHov)
                    ? DrawUtils::ScaleAlpha(colAccent, fgAlpha)
                    : DrawUtils::ScaleAlpha(colBorder, fgAlpha);

                DrawUtils::DrawRoundedRect(pDevice, boxX, boxY, boxSz, boxSz, 4.0f * uiScale, boxFill);
                DrawUtils::DrawRoundedBorder(pDevice, boxX, boxY, boxSz, boxSz, 4.0f * uiScale, 1.2f * uiScale, boxBorder);

                if (s_autoLoginCheckChecked)
                {
                    const DWORD tickCol = DrawUtils::ScaleAlpha(0xFFFFFFFFu, fgAlpha);
                    const float t = (std::max)(1.9f, 2.0f * uiScale);
                    const float p0x = boxX + boxSz * 0.22f, p0y = boxY + boxSz * 0.52f;
                    const float p1x = boxX + boxSz * 0.42f, p1y = boxY + boxSz * 0.72f;
                    const float p2x = boxX + boxSz * 0.79f, p2y = boxY + boxSz * 0.29f;
                    DrawUtils::DrawThickLine(pDevice, p0x, p0y, p1x, p1y, t, tickCol);
                    DrawUtils::DrawThickLine(pDevice, p1x - t * 0.25f, p1y + t * 0.25f, p2x, p2y, t, tickCol);
                }

                if (chkFont)
                {
                    RECT rcLbl = {
                        static_cast<LONG>(boxX + boxSz + 9.0f * uiScale),
                        static_cast<LONG>(chkY),
                        static_cast<LONG>(contentX + contentW - 76.0f * uiScale),
                        static_cast<LONG>(chkY + chkRowH)
                    };
                    const DWORD lblCol = DrawUtils::ScaleAlpha((s_autoLoginCheckChecked || chkHov) ? colText : colText2, fgAlpha);
                    chkFont->DrawTextA(nullptr, lbl, -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, lblCol);

                    RECT rcTag = {
                        static_cast<LONG>(contentX + contentW - 96.0f * uiScale),
                        static_cast<LONG>(chkY),
                        static_cast<LONG>(contentX + contentW),
                        static_cast<LONG>(chkY + chkRowH)
                    };
                    chkFont->DrawTextA(nullptr, "AutoLogin", -1, &rcTag, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                                       DrawUtils::ScaleAlpha(colMuted, fgAlpha * 0.75f));
                }
            }
        }
    }
    else
    {
        // LIST / TABLIST / TABLIST_HEADERS styled with /mods-matching option cards
        const bool showSearch = (Config::GetSearchMode() == 2) || (Config::GetSearchMode() != 3 && s_searchOpen);
        if (showSearch)
        {
            s_rcSearchBox = { contentX, curY, contentW, m.searchH };
            RectF dummyEye{};
            const char* ph = ro ? "Cauta in lista... (Ctrl+F)" : "Filter items... (Ctrl+F)";
            DrawTextInputWidget(pDevice, s_pBodyFont, s_pSmallFont, s_searchInput, s_rcSearchBox, ph,
                                s_rcSearchClear, dummyEye, false,
                                mouseX, mouseY, uiScale, fgAlpha, colAccent, colPanel, colBorder, colText, colMuted);
            curY += m.searchH + m.searchGap;
        }

        const float listContainerH = (std::max)(m.itemH, bodyBottom - curY);
        const float itemH = m.itemH;
        const float rowStep = m.rowStep;
        float listViewTop = curY;

        if (s_dialog.hasHeaders)
        {
            const float tabHdrH = 32.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, contentX, curY, contentW, tabHdrH, m.radCtrl, colPanel);
            DrawUtils::DrawRoundedBorder(pDevice, contentX, curY, contentW, tabHdrH, m.radCtrl, 1.0f * uiScale, colBorder);

            float cx = contentX + 14.0f * uiScale;
            for (int c = 0; c < s_dialog.columnCount && c < static_cast<int>(s_dialog.headerColumns.size()); ++c)
            {
                const float cw = (c < static_cast<int>(s_listColWidths.size())) ? s_listColWidths[c] : 100.0f * uiScale;
                DrawSpans(s_pSmallFont ? s_pSmallFont : s_pBodyFont, s_dialog.headerColumns[c],
                          cx, curY, tabHdrH, colMuted, fgAlpha, cx + cw - 8.0f * uiScale);
                cx += cw;
            }
            listViewTop += tabHdrH + 4.0f * uiScale;
        }

        const float listViewH = (std::max)(itemH, curY + listContainerH - listViewTop);
        const float totalListH = s_filteredRows.empty()
                                     ? 0.0f
                                     : (static_cast<float>(s_filteredRows.size()) * rowStep);
        s_maxScrollY = (std::max)(0.0f, totalListH - listViewH);
        s_scrollY = std::clamp(s_scrollY, 0.0f, s_maxScrollY);
        s_targetScrollY = std::clamp(s_targetScrollY, 0.0f, s_maxScrollY);

        const bool hasScroll = (s_maxScrollY > 0.5f);
        const float scrollW = 8.0f * uiScale;
        const float rowsWidth = contentW - (hasScroll ? (scrollW + 10.0f * uiScale) : 0.0f);
        s_rcBodyViewport = { contentX, listViewTop, rowsWidth, listViewH };

        // Outer background for unified solid list container
        DrawUtils::DrawRoundedRect(pDevice, contentX, listViewTop, rowsWidth, listViewH, m.radCtrl, colBtn);

        RECT scissor = {
            static_cast<LONG>(contentX - 1.0f),
            static_cast<LONG>(listViewTop - 1.0f),
            static_cast<LONG>(contentX + rowsWidth + 1.0f),
            static_cast<LONG>(listViewTop + listViewH + 1.0f)
        };
        pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        pDevice->SetScissorRect(&scissor);

        if (s_filteredRows.empty())
        {
            RECT rcEmpty = { static_cast<LONG>(contentX), static_cast<LONG>(listViewTop),
                             static_cast<LONG>(contentX + rowsWidth), static_cast<LONG>(listViewTop + itemH) };
            if (s_pBodyFont)
                s_pBodyFont->DrawTextA(nullptr, ro ? "Niciun rezultat gasit" : "No matching items", -1,
                                       &rcEmpty, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                                       DrawUtils::ScaleAlpha(colMuted, fgAlpha));
        }
        else
        {
            const int firstRow = (std::max)(0, static_cast<int>(floorf(s_scrollY / rowStep)));
            const int lastRow = (std::min)(static_cast<int>(s_filteredRows.size()) - 1,
                                           static_cast<int>(ceilf((s_scrollY + listViewH) / rowStep)));

            for (int vIdx = firstRow; vIdx <= lastRow; ++vIdx)
            {
                const auto& row = s_dialog.rows[s_filteredRows[vIdx]];
                const float ry = listViewTop + static_cast<float>(vIdx) * rowStep - s_scrollY;
                const bool isSel = (row.originalIndex == s_selectedOriginalIndex);
                const float visTop = (std::max)(ry, listViewTop);
                const float visBot = (std::min)(ry + itemH, listViewTop + listViewH);
                const bool isHov = (!SettingsMenu::IsOpen() && !s_draggingWin && !s_draggingScrollbar &&
                                    mouseX >= contentX && mouseX <= contentX + rowsWidth &&
                                    mouseY >= visTop && mouseY <= visBot);

                if (isSel)
                {
                    const DWORD selFill = (isHov && lmbDownNow) ? colBtnAct : (isHov ? colRowSelHover : colRowSel);
                    DrawUtils::DrawFilledBox(pDevice, contentX, ry, rowsWidth, itemH, selFill);

                    const float barPadY = 4.0f * uiScale;
                    DrawUtils::DrawFilledBox(pDevice, contentX + 1.0f * uiScale, ry + barPadY,
                                             3.0f * uiScale, itemH - barPadY * 2.0f,
                                             DrawUtils::ScaleAlpha(colAccent, fgAlpha));
                }
                else if (isHov)
                {
                    const DWORD hovFill = lmbDownNow ? colRowAct : colRowHov;
                    DrawUtils::DrawFilledBox(pDevice, contentX, ry, rowsWidth, itemH, hovFill);
                }

                // Single hairline divider between tied rows (only 1 line, never 2 lines!)
                if (vIdx < static_cast<int>(s_filteredRows.size()) - 1)
                {
                    DrawUtils::DrawFilledBox(pDevice, contentX, ry + itemH - 1.0f, rowsWidth, 1.0f, colLine);
                }

                float cx = contentX + 14.0f * uiScale;
                for (int c = 0; c < s_dialog.columnCount && c < static_cast<int>(row.columns.size()); ++c)
                {
                    const float cw = (c < static_cast<int>(s_listColWidths.size())) ? s_listColWidths[c] : 100.0f * uiScale;
                    const float cellRight = (c == s_dialog.columnCount - 1) ? (contentX + rowsWidth - 12.0f * uiScale) : (cx + cw - 8.0f * uiScale);
                    DrawSpans(s_pBodyFont, row.columns[c], cx, ry, itemH, isSel ? colText : colText2, fgAlpha, cellRight);
                    cx += cw;
                }
            }
        }

        pDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);

        // Outer border for the unified solid list container
        DrawUtils::DrawRoundedBorder(pDevice, contentX, listViewTop, rowsWidth, listViewH, m.radCtrl, 1.0f * uiScale, colBorder);

        if (hasScroll)
        {
            const float trackX = contentX + contentW - scrollW - 2.0f * uiScale;
            const float trackY = listViewTop;
            const float trackH = listViewH;
            s_rcScrollTrack = { trackX, trackY, scrollW, trackH };
            const float thumbH = (std::max)(28.0f * uiScale, trackH * (listViewH / totalListH));
            const float thumbY = trackY + (s_scrollY / s_maxScrollY) * (trackH - thumbH);
            s_rcScrollThumb = { trackX, thumbY, scrollW, thumbH };

            DrawUtils::DrawRoundedRect(pDevice, trackX, trackY, scrollW, trackH, scrollW * 0.5f, DrawUtils::ScaleAlpha(colBtn, fgAlpha));
            const bool thumbHov = s_rcScrollThumb.Contains(mouseX, mouseY) || s_draggingScrollbar;
            const DWORD thumbCol = thumbHov ? DrawUtils::MakeColor(255, 78, 78, 122, fgAlpha) : DrawUtils::MakeColor(255, 59, 59, 94, fgAlpha);
            DrawUtils::DrawRoundedRect(pDevice, trackX, thumbY, scrollW, thumbH, scrollW * 0.5f, thumbCol);
        }
    }

    // Footer buttons matching /mods (both Select and Close share the same clean #050509 + #23232F style)
    const float footerY = wy + s_winH - footerH;
    DrawUtils::DrawFilledBox(pDevice, wx + padX, footerY, s_winW - padX * 2.0f, 1.0f, colLine);

    const float btnH = m.btnH;
    const float btnY = footerY + (footerH - btnH) * 0.5f;
    const float btn1W = (std::max)(118.0f * uiScale, MeasureTextWidthRaw(s_pBodyFont, s_dialog.button1.c_str(), static_cast<int>(s_dialog.button1.size())) + 40.0f * uiScale);
    const float btn2W = s_dialog.button2.empty() ? 0.0f : (std::max)(118.0f * uiScale, MeasureTextWidthRaw(s_pBodyFont, s_dialog.button2.c_str(), static_cast<int>(s_dialog.button2.size())) + 40.0f * uiScale);

    const float totalBtnsW = btn1W + (btn2W > 0.0f ? (btn2W + 10.0f * uiScale) : 0.0f);
    float btnsStartX = wx + (s_winW - totalBtnsW) * 0.5f;

    // Only show a subtle match count when the user is actively filtering with Search
    // (avoids confusing "1 / 2" that looks like pagination on short lists)
    if (isListStyle && s_pSmallFont && !s_dialog.rows.empty() && !s_searchInput.text.empty())
    {
        const int matchCount = static_cast<int>(s_filteredRows.size());
        char cntBuf[48];
        sprintf_s(cntBuf, "%d %s", matchCount, (matchCount == 1) ? "result" : "results");

        const float cntW = MeasureTextWidthRaw(s_pSmallFont, cntBuf, static_cast<int>(strlen(cntBuf)));
        if (s_winW - padX * 2.0f > totalBtnsW + cntW + 24.0f * uiScale)
        {
            RECT rcCnt = { static_cast<LONG>(wx + padX), static_cast<LONG>(footerY), static_cast<LONG>(wx + padX + cntW + 20.0f), static_cast<LONG>(footerY + footerH) };
            s_pSmallFont->DrawTextA(nullptr, cntBuf, -1, &rcCnt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, DrawUtils::ScaleAlpha(colMuted, fgAlpha));
            btnsStartX = wx + s_winW - padX - totalBtnsW;
        }
    }

    s_rcBtn1 = { btnsStartX, btnY, btn1W, btnH };
    DrawDialogFooterButton(pDevice, s_pBodyFont, s_dialog.button1.c_str(), s_rcBtn1, uiScale, fgAlpha,
                           mouseX, mouseY, lmbDownNow, colBtn, colBtnHover, colBtnAct, colBorder, colBorHover, colText);
    {
        int drawRet = s_pBodyFont ? 1 : -1;
        if (s_pBodyFont)
        {
            RECT rcMeas = { 0, 0, 0, 0 };
            drawRet = s_pBodyFont->DrawTextA(nullptr, s_dialog.button1.c_str(), -1, &rcMeas, DT_CALCRECT | DT_SINGLELINE, 0);
        }
        if (!s_loggedFirstDraw)
        {
            s_loggedFirstDraw = true;
            WriteDiagLog("[Dialogs] FirstDraw: win=(%.0f,%.0f,%.0f,%.0f) uiScale=%.3f sceneFlag=%u btn1DrawRet=%d",
                         s_winX, s_winY, s_winW, s_winH, uiScale,
                         static_cast<unsigned>(*reinterpret_cast<const uint8_t*>(0xC97C54)), drawRet);
        }
        if (!s_loggedOpaqueDraw && fgAlpha >= 0.99f)
        {
            s_loggedOpaqueDraw = true;
            HWND hWnd = RsGlobal.ps ? RsGlobal.ps->window : nullptr;
            void* curProc = hWnd ? reinterpret_cast<void*>(GetWindowLongPtrA(hWnd, GWLP_WNDPROC)) : nullptr;
            WriteDiagLog("[Dialogs] OpaqueDraw: sceneFlag=%u btn1DrawRet=%d curWndProc=%p",
                         static_cast<unsigned>(*reinterpret_cast<const uint8_t*>(0xC97C54)), drawRet, curProc);
        }
    }

    s_rcBtn2 = {};
    if (btn2W > 0.0f)
    {
        s_rcBtn2 = { btnsStartX + btn1W + 10.0f * uiScale, btnY, btn2W, btnH };
        DrawDialogFooterButton(pDevice, s_pBodyFont, s_dialog.button2.c_str(), s_rcBtn2, uiScale, fgAlpha,
                               mouseX, mouseY, lmbDownNow, colBtn, colBtnHover, colBtnAct, colBorder, colBorHover, colText);
    }

    // Outer window border
    DrawUtils::DrawRoundedBorder(pDevice, wx, wy, s_winW, s_winH, m.radWin, 1.0f * uiScale, colBorder);

    // Copied toast pill
    if (s_copiedToastTick != 0 && GetTickCount() - s_copiedToastTick < 1300 && s_pSmallFont)
    {
        const char* msg = ro ? "Copiat!" : "Copied!";
        const float tw = 96.0f * uiScale;
        const float th = 28.0f * uiScale;
        const float tx = wx + (s_winW - tw) * 0.5f;
        const float ty = wy - th - 8.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, tx, ty, tw, th, m.radCtrl, colPanel);
        DrawUtils::DrawRoundedBorder(pDevice, tx, ty, tw, th, m.radCtrl, 1.0f * uiScale, colBorder);
        RECT rcT = { static_cast<LONG>(tx), static_cast<LONG>(ty), static_cast<LONG>(tx + tw), static_cast<LONG>(ty + th) };
        s_pSmallFont->DrawTextA(nullptr, msg, -1, &rcT, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, colText);
    }

    // Hover tooltip for the AutoLogin "Remember password" checkbox
    if (!SettingsMenu::IsOpen() && s_autoLoginCheckVisible &&
        s_rcAutoLoginCheck.Contains(mouseX, mouseY) && s_pSmallFont)
    {
        const bool uiRo = ModuriNav::Romanian();
        const char* tip1 = uiRo
            ? "Te logheaza automat data viitoare pe acest cont"
            : "Logs you in automatically next time on this account";
        const char* tip2 = uiRo
            ? "Salvata local, criptata (Windows DPAPI). Setari: /autologin"
            : "Saved locally & encrypted (Windows DPAPI). Manage: /autologin";

        const float w1 = MeasureTextWidthRaw(s_pSmallFont, tip1, static_cast<int>(strlen(tip1)));
        const float w2 = MeasureTextWidthRaw(s_pSmallFont, tip2, static_cast<int>(strlen(tip2)));
        const float padT = 12.0f * uiScale;
        const float tipW = (std::max)(w1, w2) + padT * 2.0f + 6.0f * uiScale;
        const float lineH = 18.0f * uiScale;
        const float tipH = lineH * 2.0f + 14.0f * uiScale;

        // Float cleanly just below the dialog window so Login / Cancel buttons stay 100% visible
        float tipX = wx + (s_winW - tipW) * 0.5f;
        float tipY = wy + s_winH + 8.0f * uiScale;
        if (tipX < 10.0f) tipX = 10.0f;
        if (tipX + tipW > screenW - 10.0f) tipX = (std::max)(10.0f, screenW - tipW - 10.0f);
        if (tipY + tipH > screenH - 10.0f) tipY = (std::max)(10.0f, wy - tipH - 8.0f * uiScale);

        // Soft shadow + dark tooltip card + accent left bar
        DrawUtils::DrawRoundedRect(pDevice, tipX + 2.0f * uiScale, tipY + 4.0f * uiScale, tipW, tipH,
                                   5.0f * uiScale, DrawUtils::ScaleAlpha(0x88000000u, fgAlpha));
        DrawUtils::DrawRoundedRect(pDevice, tipX, tipY, tipW, tipH,
                                   5.0f * uiScale, DrawUtils::ScaleAlpha(0xF611131Bu, fgAlpha));
        DrawUtils::DrawRoundedBorder(pDevice, tipX, tipY, tipW, tipH,
                                     5.0f * uiScale, 1.0f * uiScale, DrawUtils::ScaleAlpha(colAccent, fgAlpha * 0.55f));
        DrawUtils::DrawFilledBox(pDevice, tipX + 1.0f, tipY + 7.0f * uiScale,
                                 2.5f * uiScale, tipH - 14.0f * uiScale, DrawUtils::ScaleAlpha(colAccent, fgAlpha));

        RECT rc1 = {
            static_cast<LONG>(tipX + padT + 2.0f * uiScale),
            static_cast<LONG>(tipY + 7.0f * uiScale),
            static_cast<LONG>(tipX + tipW - padT),
            static_cast<LONG>(tipY + 7.0f * uiScale + lineH)
        };
        RECT rc2 = {
            rc1.left,
            static_cast<LONG>(tipY + 7.0f * uiScale + lineH),
            rc1.right,
            static_cast<LONG>(tipY + 7.0f * uiScale + lineH * 2.0f)
        };
        s_pSmallFont->DrawTextA(nullptr, tip1, -1, &rc1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                                DrawUtils::ScaleAlpha(colText, fgAlpha));
        s_pSmallFont->DrawTextA(nullptr, tip2, -1, &rc2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                                DrawUtils::ScaleAlpha(colMuted, fgAlpha));
    }

    // Draw cursor when SettingsMenu isn't covering it
    if (!SettingsMenu::IsOpen())
    {
        DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);
    }

    pStateBlock->Apply();
    pStateBlock->Release();
    pDevice->SetTransform(D3DTS_WORLD, &matWorld);
    pDevice->SetTransform(D3DTS_VIEW, &matView);
    pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
    DrawUtils::InvalidateRwCache();

    // Process mouse actions after restoring D3D state
    if (!SettingsMenu::IsOpen())
        HandleMouseInteractions(mouseX, mouseY, uiScale, isListStyle);
    else
        s_lmbWasDown = true;

    return true;
}

bool DialogRenderer::HandleWndProc(HWND /*hWnd*/, UINT msg, WPARAM wParam, LPARAM lParam)
{
    const DWORD now = GetTickCount();
    if ((msg == WM_KEYUP || msg == WM_SYSKEYUP) && wParam == VK_RETURN && now < s_suppressReturnUntilTick)
        return true;
    if (msg == WM_CHAR && (wParam & 0xFF) == '\r' && now < s_suppressReturnUntilTick)
        return true;

    if (!IsCustomDialogVisible())
        return false;

    // Never block F8 screenshots or Alt+Enter/system hotkeys
    if (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP)
    {
        if (wParam == VK_F8 || wParam == VK_SNAPSHOT || (msg == WM_SYSKEYDOWN && wParam == VK_RETURN))
            return false;
    }

    // Small open grace period on ENTER/ESC? Only guard against accidental held key repeat on open
    const bool isListStyle = (s_dialog.style == SampDialogStyle::List ||
                              s_dialog.style == SampDialogStyle::TabList ||
                              s_dialog.style == SampDialogStyle::TabListHeaders);

    if (msg == WM_MOUSEWHEEL)
    {
        const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        const float step = isListStyle ? (s_rowStepPx * 2.0f) : ((static_cast<float>(s_loadedFontHeight) + 5.0f) * 2.5f);
        s_targetScrollY = std::clamp(s_targetScrollY - (static_cast<float>(delta) / 120.0f) * step, 0.0f, s_maxScrollY);
        return true;
    }

    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
        msg == WM_MOUSEMOVE || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN)
    {
        return true;
    }

    // Never swallow mouse button-up events so GTA SA never gets a stuck mouse button
    // if a dialog opened mid-click.
    if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP)
    {
        return false;
    }

    if (msg == WM_KEYDOWN)
    {
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

        // Allow F6 to open chat when not actively typing in an input/search field
        if (wParam == VK_F6 && !s_mainInput.focused && !s_searchInput.focused)
            return false;

        if (wParam == VK_ESCAPE)
        {
            if (isListStyle && s_searchOpen && !s_searchInput.text.empty())
            {
                s_searchInput.Reset("", false, 64, false);
                ApplySearchFilter(true);
                return true;
            }
            if (isListStyle && s_searchOpen && Config::GetSearchMode() == 0)
            {
                s_searchOpen = false;
                s_searchInput.focused = false;
                s_layoutDirty = true;
                return true;
            }
            SubmitDialog(0);
            return true;
        }

        if (wParam == VK_RETURN)
        {
            // Never submit twice on held Enter key-repeat or right as a new dialog opens
            if ((lParam & 0x40000000) == 0 && (now - s_lastShowTick) > 120)
                SubmitDialog(1);
            return true;
        }

        if (ctrl && wParam == 'F' && isListStyle && Config::GetSearchMode() != 3)
        {
            if (!s_searchOpen)
            {
                s_searchOpen = true;
                s_layoutDirty = true;
            }
            s_searchInput.focused = true;
            s_searchInput.SelectAll();
            return true;
        }

        if (ctrl && wParam == 'C' && s_dialog.style == SampDialogStyle::MsgBox && !s_dialog.plainCopyText.empty())
        {
            CopyToClipboard(s_dialog.plainCopyText);
            s_copiedToastTick = now;
            return true;
        }

        if (s_mainInput.focused && HandleInputKeyDown(s_mainInput, wParam, ctrl, shift))
            return true;

        if (s_searchInput.focused)
        {
            const std::string prev = s_searchInput.text;
            if (HandleInputKeyDown(s_searchInput, wParam, ctrl, shift))
            {
                if (s_searchInput.text != prev)
                {
                    ApplySearchFilter(true);
                    s_targetScrollY = 0.0f;
                    s_scrollY = 0.0f;
                }
                return true;
            }
        }

        // List / MsgBox keyboard scrolling & row selection
        if (isListStyle && !s_filteredRows.empty())
        {
            int curVis = 0;
            for (int i = 0; i < static_cast<int>(s_filteredRows.size()); ++i)
            {
                if (s_dialog.rows[s_filteredRows[i]].originalIndex == s_selectedOriginalIndex)
                {
                    curVis = i;
                    break;
                }
            }
            const int maxVis = static_cast<int>(s_filteredRows.size()) - 1;
            const int pageStep = (std::max)(1, static_cast<int>(s_rcBodyViewport.h / (std::max)(1.0f, s_rowStepPx)) - 1);

            if (wParam == VK_UP)
            {
                curVis = (curVis > 0) ? (curVis - 1) : maxVis;
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[curVis]].originalIndex;
                EnsureSelectedRowVisible();
                return true;
            }
            if (wParam == VK_DOWN)
            {
                curVis = (curVis < maxVis) ? (curVis + 1) : 0;
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[curVis]].originalIndex;
                EnsureSelectedRowVisible();
                return true;
            }
            if (wParam == VK_PRIOR)
            {
                curVis = (std::max)(0, curVis - pageStep);
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[curVis]].originalIndex;
                EnsureSelectedRowVisible();
                return true;
            }
            if (wParam == VK_NEXT)
            {
                curVis = (std::min)(maxVis, curVis + pageStep);
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[curVis]].originalIndex;
                EnsureSelectedRowVisible();
                return true;
            }
            if (wParam == VK_HOME && !s_searchInput.focused)
            {
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[0]].originalIndex;
                EnsureSelectedRowVisible();
                return true;
            }
            if (wParam == VK_END && !s_searchInput.focused)
            {
                s_selectedOriginalIndex = s_dialog.rows[s_filteredRows[maxVis]].originalIndex;
                EnsureSelectedRowVisible();
                return true;
            }
        }
        else if (!isListStyle)
        {
            const float msgLineH = static_cast<float>(s_loadedFontHeight) + 5.0f;
            if (wParam == VK_UP)
                s_targetScrollY = std::clamp(s_targetScrollY - msgLineH * 2.0f, 0.0f, s_maxScrollY);
            else if (wParam == VK_DOWN)
                s_targetScrollY = std::clamp(s_targetScrollY + msgLineH * 2.0f, 0.0f, s_maxScrollY);
            else if (wParam == VK_PRIOR)
                s_targetScrollY = std::clamp(s_targetScrollY - (std::max)(msgLineH, s_rcBodyViewport.h * 0.85f), 0.0f, s_maxScrollY);
            else if (wParam == VK_NEXT)
                s_targetScrollY = std::clamp(s_targetScrollY + (std::max)(msgLineH, s_rcBodyViewport.h * 0.85f), 0.0f, s_maxScrollY);
            else if (wParam == VK_SPACE && !s_mainInput.focused)
            {
                SubmitDialog(1);
                return true;
            }
        }

        return true;
    }

    if (msg == WM_KEYUP || msg == WM_SYSKEYUP)
    {
        // Swallow ESC and RETURN key-up so GTA SA / SA-MP's native CDialog never
        // receives a stale key-up (e.g. submitting a newly opened server dialog).
        return (wParam == VK_ESCAPE || wParam == VK_RETURN);
    }

    if (msg == WM_CHAR)
    {
        const char ch = static_cast<char>(wParam & 0xFF);
        if (s_mainInput.focused)
        {
            HandleInputChar(s_mainInput, ch);
            return true;
        }
        if (s_searchInput.focused)
        {
            const std::string prev = s_searchInput.text;
            HandleInputChar(s_searchInput, ch);
            if (s_searchInput.text != prev)
            {
                ApplySearchFilter(true);
                s_targetScrollY = 0.0f;
                s_scrollY = 0.0f;
            }
            return true;
        }
        return true;
    }

    return false;
}

bool DialogRenderer::SetExternalInputText(const char* text)
{
    if (!s_hasDialog || !text)
        return false;

    const bool isInput = (s_dialog.style == SampDialogStyle::Input ||
                          s_dialog.style == SampDialogStyle::Password);
    if (!isInput)
        return false;

    const bool isPassword = (s_dialog.style == SampDialogStyle::Password);
    s_mainInput.Reset(text, false, 128, isPassword);
    s_mainInput.focused = true;
    if (s_currentDialogPtr)
        SampUtils::SetEditboxText(s_currentDialogPtr, s_mainInput.text.c_str());
    return true;
}

bool DialogRenderer::GetExternalInputText(char* outBuf, int outSize)
{
    if (!outBuf || outSize <= 0)
        return false;

    outBuf[0] = '\0';
    if (!s_hasDialog)
        return false;

    const bool isInput = (s_dialog.style == SampDialogStyle::Input ||
                          s_dialog.style == SampDialogStyle::Password);
    if (!isInput)
        return false;

    const size_t copyLen = (std::min)(s_mainInput.text.size(), static_cast<size_t>(outSize - 1));
    if (copyLen > 0)
        memcpy(outBuf, s_mainInput.text.data(), copyLen);
    outBuf[copyLen] = '\0';
    return true;
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_Dialogs_SetInputText(const char* text)
{
    return DialogRenderer::SetExternalInputText(text);
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_Dialogs_GetInputText(char* outBuf, int outSize)
{
    return DialogRenderer::GetExternalInputText(outBuf, outSize);
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_Dialogs_GetAutoLoginSaveCheck(int dialogId, bool* outVisible, bool* outChecked)
{
    if (outVisible) *outVisible = false;
    if (outChecked) *outChecked = false;
    if (!Config::GetEnabled() || !s_autoLoginCheckVisible || s_autoLoginCheckDialogId != dialogId)
        return false;
    if (outVisible) *outVisible = true;
    if (outChecked) *outChecked = s_autoLoginCheckChecked;
    return true;
}
