#include "Config.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <unordered_map>

namespace
{
    bool s_enabled = true;
    int s_language = 0;
    int s_themeStyle = 0;
    int s_accentR = 139;
    int s_accentG = 92;
    int s_accentB = 246;
    int s_fontSize = 21;
    int s_opacity = 100;
    int s_backdropDim = 0;
    int s_searchMode = 1;
    bool s_animations = true;
    bool s_saveDialogData = true;
    bool s_showInputLang = true;
    bool s_showDialogId = false;
    bool s_rememberPos = false;

    std::string s_asiDir;
    std::string s_iniPath;
    std::string s_dataIniPath;
    bool s_pathsInit = false;
    bool s_dataLoaded = false;

    std::unordered_map<uint64_t, SavedDialogData> s_savedDialogs;

    void EnsurePaths()
    {
        if (s_pathsInit)
            return;
        s_pathsInit = true;

        char dllPath[MAX_PATH] = { 0 };
        HMODULE hSelf = NULL;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(&EnsurePaths), &hSelf) && hSelf)
        {
            GetModuleFileNameA(hSelf, dllPath, MAX_PATH);
            char* slash = strrchr(dllPath, '\\');
            if (slash)
                *(slash + 1) = '\0';
            s_asiDir = dllPath;
        }

        if (!s_asiDir.empty())
        {
            s_iniPath = s_asiDir + "Dialogs.ini";
            s_dataIniPath = s_asiDir + "DialogsData.ini";
        }
        else
        {
            s_iniPath = "Dialogs.ini";
            s_dataIniPath = "DialogsData.ini";
        }
    }

    uint32_t Fnv1a32(const std::string& text)
    {
        uint32_t h = 2166136261u;
        for (unsigned char c : text)
        {
            h ^= c;
            h *= 16777619u;
        }
        return h;
    }

    std::string EscapeIniValue(const std::string& raw)
    {
        std::string out;
        out.reserve(raw.size());
        for (unsigned char c : raw)
        {
            if (c == '\\')
                out += "\\\\";
            else if (c == '\r' || c == '\n')
                continue;
            else
                out.push_back(static_cast<char>(c));
        }
        return out;
    }

    std::string UnescapeIniValue(const std::string& escaped)
    {
        std::string out;
        out.reserve(escaped.size());
        for (size_t i = 0; i < escaped.size(); ++i)
        {
            if (escaped[i] == '\\' && i + 1 < escaped.size() && escaped[i + 1] == '\\')
            {
                out.push_back('\\');
                ++i;
            }
            else
            {
                out.push_back(escaped[i]);
            }
        }
        return out;
    }
}

void Config::Load()
{
    EnsurePaths();
    const char* p = s_iniPath.c_str();

    s_enabled       = GetPrivateProfileIntA("Settings", "Enabled", 1, p) != 0;
    s_language      = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "Language", 0, p)), 0, 1);
    s_themeStyle    = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "ThemeStyle", 0, p)), 0, 2);
    s_accentR       = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "AccentR", 139, p)), 0, 255);
    s_accentG       = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "AccentG", 92, p)), 0, 255);
    s_accentB       = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "AccentB", 246, p)), 0, 255);
    s_fontSize      = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "FontSize", 21, p)), 13, 26);
    s_opacity       = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "Opacity", 100, p)), 65, 100);
    s_backdropDim   = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "BackdropDim", 0, p)), 0, 70);
    s_searchMode    = std::clamp(static_cast<int>(GetPrivateProfileIntA("Settings", "SearchMode", 1, p)), 0, 3);
    s_animations    = GetPrivateProfileIntA("Settings", "Animations", 1, p) != 0;
    s_saveDialogData = GetPrivateProfileIntA("Settings", "SaveDialogData", 1, p) != 0;
    s_showInputLang = GetPrivateProfileIntA("Settings", "ShowInputLang", 1, p) != 0;
    s_showDialogId  = GetPrivateProfileIntA("Settings", "ShowDialogId", 0, p) != 0;
    s_rememberPos   = GetPrivateProfileIntA("Settings", "RememberPos", 0, p) != 0;

    if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES)
    {
        Save();
    }
}

void Config::Save()
{
    EnsurePaths();
    const char* p = s_iniPath.c_str();
    char buf[32];

    auto writeInt = [&](const char* key, int val) {
        sprintf_s(buf, "%d", val);
        WritePrivateProfileStringA("Settings", key, buf, p);
    };

    writeInt("Enabled", s_enabled ? 1 : 0);
    writeInt("Language", s_language);
    writeInt("ThemeStyle", s_themeStyle);
    writeInt("AccentR", s_accentR);
    writeInt("AccentG", s_accentG);
    writeInt("AccentB", s_accentB);
    writeInt("FontSize", s_fontSize);
    writeInt("Opacity", s_opacity);
    writeInt("BackdropDim", s_backdropDim);
    writeInt("SearchMode", s_searchMode);
    writeInt("Animations", s_animations ? 1 : 0);
    writeInt("SaveDialogData", s_saveDialogData ? 1 : 0);
    writeInt("ShowInputLang", s_showInputLang ? 1 : 0);
    writeInt("ShowDialogId", s_showDialogId ? 1 : 0);
    writeInt("RememberPos", s_rememberPos ? 1 : 0);
}

void Config::ResetToDefault()
{
    s_enabled = true;
    s_themeStyle = 0;
    s_accentR = 139;
    s_accentG = 92;
    s_accentB = 246;
    s_fontSize = 21;
    s_opacity = 100;
    s_backdropDim = 0;
    s_searchMode = 1;
    s_animations = true;
    s_saveDialogData = true;
    s_showInputLang = true;
    s_showDialogId = false;
    s_rememberPos = false;
    Save();
}

const std::string& Config::GetIniPath()
{
    EnsurePaths();
    return s_iniPath;
}

bool Config::GetEnabled() { return s_enabled; }
void Config::SetEnabled(bool val) { s_enabled = val; }

int Config::GetLanguage() { return s_language; }
void Config::SetLanguage(int val) { s_language = std::clamp(val, 0, 1); }

int Config::GetThemeStyle() { return s_themeStyle; }
void Config::SetThemeStyle(int val) { s_themeStyle = std::clamp(val, 0, 2); }

void Config::GetAccentColor(int& r, int& g, int& b)
{
    r = s_accentR;
    g = s_accentG;
    b = s_accentB;
}

void Config::SetAccentColor(int r, int g, int b)
{
    s_accentR = std::clamp(r, 0, 255);
    s_accentG = std::clamp(g, 0, 255);
    s_accentB = std::clamp(b, 0, 255);
}

int Config::GetFontSize() { return s_fontSize; }
void Config::SetFontSize(int val) { s_fontSize = std::clamp(val, 13, 26); }

int Config::GetOpacity() { return s_opacity; }
void Config::SetOpacity(int val) { s_opacity = std::clamp(val, 65, 100); }

int Config::GetBackdropDim() { return s_backdropDim; }
void Config::SetBackdropDim(int val) { s_backdropDim = std::clamp(val, 0, 70); }

int Config::GetSearchMode() { return s_searchMode; }
void Config::SetSearchMode(int val) { s_searchMode = std::clamp(val, 0, 3); }

bool Config::GetAnimations() { return s_animations; }
void Config::SetAnimations(bool val) { s_animations = val; }

bool Config::GetSaveDialogData() { return s_saveDialogData; }
void Config::SetSaveDialogData(bool val) { s_saveDialogData = val; }

bool Config::GetShowInputLang() { return s_showInputLang; }
void Config::SetShowInputLang(bool val) { s_showInputLang = val; }

bool Config::GetShowDialogId() { return s_showDialogId; }
void Config::SetShowDialogId(bool val) { s_showDialogId = val; }

bool Config::GetRememberPos() { return s_rememberPos; }
void Config::SetRememberPos(bool val) { s_rememberPos = val; }

uint64_t Config::MakeDialogKey(int dialogId, const std::string& strippedCaption)
{
    const uint32_t idPart = static_cast<uint32_t>(dialogId & 0xFFFF);
    const uint32_t capHash = Fnv1a32(strippedCaption);
    return (static_cast<uint64_t>(idPart) << 32) | static_cast<uint64_t>(capHash);
}

bool Config::TryGetSavedDialogData(uint64_t key, SavedDialogData& outData)
{
    if (!s_saveDialogData)
        return false;

    EnsurePaths();
    auto it = s_savedDialogs.find(key);
    if (it != s_savedDialogs.end())
    {
        outData = it->second;
        return true;
    }

    char sec[32];
    sprintf_s(sec, "%016llX", static_cast<unsigned long long>(key));
    const int exists = GetPrivateProfileIntA(sec, "Exists", 0, s_dataIniPath.c_str());
    if (!exists)
        return false;

    SavedDialogData loaded;
    loaded.selectedIndex = static_cast<int>(GetPrivateProfileIntA(sec, "Sel", 0, s_dataIniPath.c_str()));
    loaded.scrollY = static_cast<float>(GetPrivateProfileIntA(sec, "Scroll", 0, s_dataIniPath.c_str()));

    char textBuf[512] = { 0 };
    GetPrivateProfileStringA(sec, "Text", "", textBuf, sizeof(textBuf), s_dataIniPath.c_str());
    loaded.inputText = UnescapeIniValue(textBuf);

    s_savedDialogs[key] = loaded;
    outData = loaded;
    return true;
}

void Config::SaveDialogDataEntry(uint64_t key, const SavedDialogData& data)
{
    if (!s_saveDialogData)
        return;

    EnsurePaths();
    s_savedDialogs[key] = data;

    char sec[32];
    sprintf_s(sec, "%016llX", static_cast<unsigned long long>(key));

    char buf[32];
    WritePrivateProfileStringA(sec, "Exists", "1", s_dataIniPath.c_str());
    sprintf_s(buf, "%d", data.selectedIndex);
    WritePrivateProfileStringA(sec, "Sel", buf, s_dataIniPath.c_str());
    sprintf_s(buf, "%d", static_cast<int>(data.scrollY + 0.5f));
    WritePrivateProfileStringA(sec, "Scroll", buf, s_dataIniPath.c_str());
    const std::string esc = EscapeIniValue(data.inputText);
    WritePrivateProfileStringA(sec, "Text", esc.c_str(), s_dataIniPath.c_str());
}

const std::string& Config::GetAsiDir()
{
    EnsurePaths();
    return s_asiDir;
}
