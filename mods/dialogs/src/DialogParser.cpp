#include "DialogParser.h"
#include <algorithm>
#include <cctype>

namespace
{
    bool ParseHex6(const char* s, DWORD& outColor)
    {
        if (!s)
            return false;
        unsigned int rgb = 0;
        for (int i = 0; i < 6; ++i)
        {
            char c = s[i];
            unsigned int v = 0;
            if (c >= '0' && c <= '9')      v = static_cast<unsigned int>(c - '0');
            else if (c >= 'a' && c <= 'f') v = static_cast<unsigned int>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v = static_cast<unsigned int>(c - 'A' + 10);
            else return false;
            rgb = (rgb << 4) | v;
        }
        outColor = 0xFF000000u | rgb;
        return true;
    }

    std::string CleanLineEndings(const char* raw)
    {
        if (!raw)
            return {};
        std::string out;
        out.reserve(strlen(raw));
        for (const char* p = raw; *p; ++p)
        {
            if (*p != '\r')
                out.push_back(*p);
        }
        return out;
    }

    std::vector<std::string> SplitTabColumnsSamp(const std::string& line)
    {
        // Matches samp.dll CDialog::GetToken (0x6B170): skips leading '\t', splits up to 4 columns on '\t+'
        std::vector<std::string> cols;
        size_t i = 0;
        const size_t n = line.size();
        while (i < n && line[i] == '\t')
            ++i;

        while (i < n && cols.size() < 4)
        {
            size_t next = line.find('\t', i);
            if (next == std::string::npos)
            {
                cols.push_back(line.substr(i));
                break;
            }
            cols.push_back(line.substr(i, next - i));
            i = next;
            while (i < n && line[i] == '\t')
                ++i;
        }
        if (cols.empty())
            cols.push_back("");
        return cols;
    }
}

std::string DialogParser::ToAsciiLower(const std::string& input)
{
    std::string out = input;
    for (char& ch : out)
    {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc >= 'A' && uc <= 'Z')
            ch = static_cast<char>(uc + ('a' - 'A'));
    }
    return out;
}

void DialogParser::ParseSpans(const std::string& input, DWORD defaultColor, DWORD& activeColor,
                              bool& activeIsDefault, std::vector<ColorSpan>& outSpans, std::string* outStripped)
{
    outSpans.clear();
    if (outStripped)
        outStripped->clear();

    std::string curText;
    curText.reserve(input.size());

    auto flush = [&]() {
        if (!curText.empty())
        {
            outSpans.push_back({ curText, activeColor, activeIsDefault });
            if (outStripped)
                *outStripped += curText;
            curText.clear();
        }
    };

    const size_t n = input.size();
    for (size_t i = 0; i < n; ++i)
    {
        if (input[i] == '{' && i + 7 < n && input[i + 7] == '}')
        {
            DWORD newCol = 0;
            if (ParseHex6(&input[i + 1], newCol))
            {
                flush();
                activeColor = newCol;
                activeIsDefault = false;
                i += 7;
                continue;
            }
        }
        curText.push_back(input[i]);
    }
    flush();

    if (outSpans.empty())
    {
        outSpans.push_back({ "", activeColor, activeIsDefault });
    }
}

std::string DialogParser::StripColorTags(const std::string& input)
{
    std::string out;
    out.reserve(input.size());
    const size_t n = input.size();
    for (size_t i = 0; i < n; ++i)
    {
        DWORD dummy = 0;
        if (input[i] == '{' && i + 7 < n && input[i + 7] == '}' && ParseHex6(&input[i + 1], dummy))
        {
            i += 7;
            continue;
        }
        out.push_back(input[i]);
    }
    return out;
}

ParsedDialog DialogParser::Parse(int id, int styleInt, const char* szCaption, const char* szText,
                                 const char* szButton1, const char* szButton2)
{
    ParsedDialog dlg;
    dlg.id = id;
    if (styleInt < 0 || styleInt > 5)
        styleInt = 0;
    dlg.style = static_cast<SampDialogStyle>(styleInt);

    constexpr DWORD kDefaultTextCol = 0xFFE8E8F0;

    // Caption
    {
        DWORD activeCol = kDefaultTextCol;
        bool activeDef = true;
        ParseSpans(CleanLineEndings(szCaption), kDefaultTextCol, activeCol, activeDef,
                   dlg.captionSpans, &dlg.strippedCaption);
    }

    dlg.button1 = StripColorTags(CleanLineEndings(szButton1));
    dlg.button2 = StripColorTags(CleanLineEndings(szButton2));

    const std::string cleanBody = CleanLineEndings(szText);

    if (dlg.style == SampDialogStyle::MsgBox ||
        dlg.style == SampDialogStyle::Input ||
        dlg.style == SampDialogStyle::Password)
    {
        DWORD activeCol = kDefaultTextCol;
        bool activeDef = true;

        std::string plainCopy;
        plainCopy.reserve(cleanBody.size());

        size_t pos = 0;
        while (pos <= cleanBody.size())
        {
            size_t nl = cleanBody.find('\n', pos);
            std::string line = (nl == std::string::npos) ? cleanBody.substr(pos) : cleanBody.substr(pos, nl - pos);

            MsgBoxLine mline;
            if (line.empty())
            {
                mline.isEmpty = true;
            }
            else
            {
                // Split by '\t' so tab-aligned /stats or /help lines align cleanly
                size_t tPos = 0;
                while (tPos <= line.size())
                {
                    size_t tab = line.find('\t', tPos);
                    std::string seg = (tab == std::string::npos) ? line.substr(tPos) : line.substr(tPos, tab - tPos);

                    std::vector<ColorSpan> spans;
                    std::string stripped;
                    ParseSpans(seg, kDefaultTextCol, activeCol, activeDef, spans, &stripped);
                    mline.tabCells.push_back(std::move(spans));

                    plainCopy += stripped;
                    if (tab == std::string::npos)
                        break;
                    plainCopy.push_back('\t');
                    tPos = tab + 1;
                }
            }

            dlg.msgLines.push_back(std::move(mline));

            if (nl == std::string::npos)
                break;
            plainCopy.push_back('\n');
            pos = nl + 1;
        }

        // Trim single trailing empty line if body ended with '\n'
        while (dlg.msgLines.size() > 1 && dlg.msgLines.back().isEmpty)
            dlg.msgLines.pop_back();

        dlg.plainCopyText = std::move(plainCopy);
    }
    else
    {
        // LIST (2), TABLIST (4), TABLIST_HEADERS (5)
        const bool isTab = (dlg.style == SampDialogStyle::TabList || dlg.style == SampDialogStyle::TabListHeaders);
        dlg.hasHeaders = (dlg.style == SampDialogStyle::TabListHeaders);

        std::vector<std::string> rawLines;
        size_t pos = 0;
        while (pos <= cleanBody.size())
        {
            size_t nl = cleanBody.find('\n', pos);
            std::string line = (nl == std::string::npos) ? cleanBody.substr(pos) : cleanBody.substr(pos, nl - pos);
            rawLines.push_back(std::move(line));
            if (nl == std::string::npos)
                break;
            pos = nl + 1;
        }

        size_t startLine = 0;
        int maxCols = 1;

        if (dlg.hasHeaders && !rawLines.empty())
        {
            const std::vector<std::string> hdrRawCols = SplitTabColumnsSamp(rawLines[0]);
            maxCols = (std::max)(maxCols, static_cast<int>(hdrRawCols.size()));
            for (const std::string& cell : hdrRawCols)
            {
                DWORD col = kDefaultTextCol;
                bool isDef = true;
                std::vector<ColorSpan> spans;
                ParseSpans(cell, kDefaultTextCol, col, isDef, spans, nullptr);
                dlg.headerColumns.push_back(std::move(spans));
            }
            startLine = 1;
        }

        int sampItemIndex = 0;
        for (size_t i = startLine; i < rawLines.size(); ++i)
        {
            const std::string& line = rawLines[i];
            if (line.empty())
                continue; // Matches samp.dll PrepareListbox / PrepareTablist empty line skip

            ListRow row;
            row.originalIndex = sampItemIndex++;

            std::string searchAccum;
            if (isTab)
            {
                const std::vector<std::string> cols = SplitTabColumnsSamp(line);
                maxCols = (std::max)(maxCols, static_cast<int>(cols.size()));
                for (const std::string& cell : cols)
                {
                    DWORD col = kDefaultTextCol;
                    bool isDef = true;
                    std::vector<ColorSpan> spans;
                    std::string stripped;
                    ParseSpans(cell, kDefaultTextCol, col, isDef, spans, &stripped);
                    row.columns.push_back(std::move(spans));
                    if (!searchAccum.empty())
                        searchAccum.push_back(' ');
                    searchAccum += stripped;
                }
            }
            else
            {
                DWORD col = kDefaultTextCol;
                bool isDef = true;
                std::vector<ColorSpan> spans;
                std::string stripped;
                ParseSpans(line, kDefaultTextCol, col, isDef, spans, &stripped);
                row.columns.push_back(std::move(spans));
                searchAccum = stripped;
            }

            row.searchLower = ToAsciiLower(searchAccum);
            dlg.rows.push_back(std::move(row));
        }

        dlg.columnCount = std::clamp(maxCols, 1, 4);
        if (dlg.hasHeaders)
        {
            while (static_cast<int>(dlg.headerColumns.size()) < dlg.columnCount)
                dlg.headerColumns.push_back({ { "", kDefaultTextCol, true } });
        }
        for (auto& r : dlg.rows)
        {
            while (static_cast<int>(r.columns.size()) < dlg.columnCount)
                r.columns.push_back({ { "", kDefaultTextCol, true } });
        }
    }

    return dlg;
}
