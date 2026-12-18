#pragma once
#include <d3d9.h>
#include <string>
#include <vector>

enum class SampDialogStyle : int
{
    MsgBox = 0,
    Input = 1,
    List = 2,
    Password = 3,
    TabList = 4,
    TabListHeaders = 5
};

struct ColorSpan
{
    std::string text;
    DWORD color = 0xFFE8E8F0;
    bool useDefaultColor = true;
};

struct MsgBoxLine
{
    std::vector<std::vector<ColorSpan>> tabCells; // usually 1 cell; >1 when line uses '\t'
    bool isEmpty = false;
};

struct ListRow
{
    int originalIndex = 0; // exact SA-MP listitem index sent to server
    std::vector<std::vector<ColorSpan>> columns;
    std::string searchLower;
};

struct ParsedDialog
{
    int id = -1;
    SampDialogStyle style = SampDialogStyle::MsgBox;
    std::vector<ColorSpan> captionSpans;
    std::string strippedCaption;
    std::string button1;
    std::string button2;

    // MsgBox / Input / Password prompt content
    std::vector<MsgBoxLine> msgLines;
    std::string plainCopyText;

    // List / TabList / TabListHeaders
    bool hasHeaders = false;
    int columnCount = 1;
    std::vector<std::vector<ColorSpan>> headerColumns;
    std::vector<ListRow> rows;
};

namespace DialogParser
{
    void ParseSpans(const std::string& input, DWORD defaultColor, DWORD& activeColor,
                    bool& activeIsDefault, std::vector<ColorSpan>& outSpans, std::string* outStripped = nullptr);

    std::string StripColorTags(const std::string& input);
    std::string ToAsciiLower(const std::string& input);

    ParsedDialog Parse(int id, int style, const char* szCaption, const char* szText,
                       const char* szButton1, const char* szButton2);
}
