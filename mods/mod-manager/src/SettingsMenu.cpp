#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include "SettingsMenu.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModLoaderConfig.h"
#include "ModuriNav.h"
#include "../../../shared/MenuRows.h"
#include "SampUtils.h"
#include "SeasonArt.h"
#include "../../../shared/EmbeddedInterFont.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    constexpr DWORD COL_WIN_BG    = D3DCOLOR_ARGB(255, 11, 11, 18);    // #0B0B12 Outer window
    constexpr DWORD COL_PANEL     = D3DCOLOR_ARGB(255, 14, 14, 22);    // #0E0E16 Inner panels / cards
    constexpr DWORD COL_BORDER    = D3DCOLOR_ARGB(255, 35, 35, 47);    // #23232F Window/card borders
    constexpr DWORD COL_BTN       = D3DCOLOR_ARGB(255, 5, 5, 9);       // #050509 Control fill
    constexpr DWORD COL_BTN_H     = D3DCOLOR_ARGB(255, 21, 21, 31);    // #15151F Button hover
    constexpr DWORD COL_BTN_ACT   = D3DCOLOR_ARGB(255, 26, 26, 38);    // #1A1A26 Button active
    constexpr DWORD COL_ROW_SEL   = D3DCOLOR_ARGB(255, 21, 21, 29);    // #15151D Selected row
    constexpr DWORD COL_PURPLE    = D3DCOLOR_ARGB(255, 255, 99, 109);  // #8B5CF6 Purple accent
    constexpr DWORD COL_TEXT      = D3DCOLOR_ARGB(255, 232, 232, 240); // #E8E8F0 Primary text
    constexpr DWORD COL_TEXT2     = D3DCOLOR_ARGB(255, 197, 203, 218); // #C5CBDA Secondary text
    constexpr DWORD COL_MUTED     = D3DCOLOR_ARGB(255, 154, 154, 176); // #9A9AB0 Muted labels
    constexpr DWORD COL_GREEN     = D3DCOLOR_ARGB(255, 34, 197, 94);   // #22C55E Success/synced
    constexpr DWORD COL_AMBER     = D3DCOLOR_ARGB(255, 245, 158, 11);  // #F59E0B Restart pending / Summer
    constexpr DWORD COL_ICE       = D3DCOLOR_ARGB(255, 56, 189, 248);  // #38BDF8 Winter ice accent
    constexpr DWORD COL_RED       = D3DCOLOR_ARGB(255, 239, 68, 68);   // #EF4444 Close hover / error
    constexpr DWORD COL_SHADOW    = D3DCOLOR_ARGB(120, 0, 0, 0);

    bool g_isOpen = false;
    ID3DXFont* g_pFont = nullptr;
    ID3DXFont* g_pTitleFont = nullptr;
    ID3DXFont* g_pSmallFont = nullptr;
    IDirect3DDevice9* g_fontDevice = nullptr;
    int g_curFontH = 0;

    IDirect3DTexture9* g_pSummerTex = nullptr;
    IDirect3DTexture9* g_pWinterTex = nullptr;
    IDirect3DDevice9* g_texDevice = nullptr;

    bool g_fontRegistered = false;
    bool g_sampCmdRegistered = false;

    DWORD g_openTick = 0;
    DWORD g_lastActionTick = 0;
    DWORD g_suppressEscUntilTick = 0;

    bool g_dragging = false;
    float g_dragOffX = 0.0f;
    float g_dragOffY = 0.0f;
    float g_winPosX = -1.0f;
    float g_winPosY = -1.0f;

    constexpr int LOW_FPS_THRESHOLD = 50;
    int g_currentFps = 0;
    int g_fpsOnOpen = 0;
    bool g_lowFpsView = false;
    bool g_fixesView = false;
    bool g_winterView = false;
    bool g_drawDistView = false;
    int  g_drawDistSliderActive = 0;
    bool g_fixesRestartDirty = false;
    bool g_psInitialCaptured = false;
    bool g_psInitialEnabled = true;

    // Live Season Switcher state (synced with Proper Shaders 12-26 INIs + ModManager.ini)
    bool g_seasonStateSynced = false;
    bool g_psSnowSupported = false;
    bool g_winterActive = false;
    bool g_snowfallEnabled = true;
    bool g_parkedCarsSnow = true;
    bool g_grassBeforeWinter = true;
    int  g_drawDistBeforeWinter = 10;
    bool g_winterHudMap = true;
    bool g_winterDecorEnabled = true;
    int  g_prevFistStyle = 0;
    int  g_prevMascotStyle = 0;
    int  g_prevMapStyle = 4;
    int  g_prevMinimapStyle = 3;
    bool g_winterBootSynced = false;
    DWORD lastSidebarFrame = 0;
    bool  otherSidebarVisible = false;

    std::string GetGameRootDir();

    std::string FindModIniPath(const char* relSub, const char* rootName)
    {
        const std::string root = GetGameRootDir();
        const std::string candidates[] = {
            root + "modloader\\ASI mods (by moduri.ro)\\" + relSub,
            root + rootName
        };
        for (const auto& p : candidates)
            if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES)
                return p;
        return "";
    }

    bool ReadIniBool(const std::string& path, const char* sec, const char* key, bool defVal)
    {
        if (path.empty()) return defVal;
        return GetPrivateProfileIntA(sec, key, defVal ? 1 : 0, path.c_str()) != 0;
    }

    void WriteIniBool(const std::string& path, const char* sec, const char* key, bool val)
    {
        if (path.empty()) return;
        WritePrivateProfileStringA(sec, key, val ? "1" : "0", path.c_str());
    }

    void SyncSampfuncsAntipause(bool enabled)
    {
        const std::string sfIni = GetGameRootDir() + "SAMPFUNCS\\sampfuncs-settings.ini";
        if (GetFileAttributesA(sfIni.c_str()) != INVALID_FILE_ATTRIBUTES)
            WritePrivateProfileStringA("general", "antipause", enabled ? "true" : "false", sfIni.c_str());
    }

    std::string g_toastText;
    DWORD g_toastTick = 0;

    void CopyTextToClipboard(const char* text)
    {
        if (!text || !text[0] || !OpenClipboard(nullptr))
            return;
        EmptyClipboard();
        size_t len = strlen(text) + 1;
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len);
        if (hMem)
        {
            void* ptr = GlobalLock(hMem);
            if (ptr)
            {
                memcpy(ptr, text, len);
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

    void ShowToast(const char* text)
    {
        g_toastText = text ? text : "";
        g_toastTick = GetTickCount();
    }

    std::wstring GetGameRootDirW()
    {
        wchar_t exePath[MAX_PATH] = { 0 };
        GetModuleFileNameW(NULL, exePath, MAX_PATH);
        wchar_t* slash = wcsrchr(exePath, L'\\');
        if (slash) *(slash + 1) = L'\0';
        return std::wstring(exePath);
    }

    std::string GetGameRootDir()
    {
        char exePath[MAX_PATH] = { 0 };
        GetModuleFileNameA(NULL, exePath, MAX_PATH);
        char* slash = strrchr(exePath, '\\');
        if (slash) *(slash + 1) = '\0';
        return std::string(exePath);
    }

    std::wstring GetProperShadersBaseIniPathW()
    {
        // 1. Prefer the exact folder of the loaded ProperShaders.asi (handles renamed/nested modloader folders & Unicode paths)
        HMODULE hPs = GetModuleHandleW(L"ProperShaders.asi");
        if (hPs)
        {
            wchar_t psPath[MAX_PATH] = { 0 };
            if (GetModuleFileNameW(hPs, psPath, MAX_PATH) > 0)
            {
                wchar_t* slash = wcsrchr(psPath, L'\\');
                if (slash)
                {
                    *(slash + 1) = L'\0';
                    std::wstring p = std::wstring(psPath) + L"settings\\ProperShaders - Base.ini";
                    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES)
                        return p;
                }
            }
        }

        const std::wstring root = GetGameRootDirW();
        const std::wstring candidates[] = {
            root + L"modloader\\Proper Shaders\\settings\\ProperShaders - Base.ini",
            root + L"Proper Shaders\\settings\\ProperShaders - Base.ini"
        };
        for (const auto& p : candidates)
        {
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES)
                return p;
        }
        return L"";
    }

    std::string GetProperShadersBaseIniPath()
    {
        const std::string root = GetGameRootDir();
        const std::string candidates[] = {
            root + "modloader\\Proper Shaders\\settings\\ProperShaders - Base.ini",
            root + "Proper Shaders\\settings\\ProperShaders - Base.ini"
        };
        for (const auto& p : candidates)
        {
            if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES)
                return p;
        }
        return "";
    }

    bool IsProperShadersIniAvailable()
    {
        return !GetProperShadersBaseIniPath().empty();
    }

    bool IsProperShadersEnabled()
    {
        std::string path = GetProperShadersBaseIniPath();
        if (path.empty()) return false;
        return GetPrivateProfileIntA("Base", "EnabledMod", 1, path.c_str()) != 0;
    }

    bool SetProperShadersEnabled(bool enabled)
    {
        std::string path = GetProperShadersBaseIniPath();
        if (path.empty()) return false;

        std::vector<std::string> lines;
        {
            std::ifstream in(path);
            if (!in.is_open()) return false;
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                lines.push_back(line);
            }
        }

        bool inBase = false;
        bool updated = false;
        for (auto& line : lines)
        {
            std::string trimmed = line;
            size_t first = trimmed.find_first_not_of(" \t");
            if (first != std::string::npos) trimmed = trimmed.substr(first);
            else trimmed.clear();

            if (!trimmed.empty() && trimmed.front() == '[')
            {
                size_t close = trimmed.find(']');
                if (close != std::string::npos)
                {
                    std::string sec = trimmed.substr(1, close - 1);
                    for (char& c : sec) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    inBase = (sec == "base");
                }
                continue;
            }

            if (inBase && !trimmed.empty() && trimmed[0] != ';' && trimmed[0] != '#')
            {
                size_t eq = line.find('=');
                if (eq != std::string::npos)
                {
                    std::string key = line.substr(0, eq);
                    size_t ks = key.find_first_not_of(" \t");
                    size_t ke = key.find_last_not_of(" \t");
                    if (ks != std::string::npos) key = key.substr(ks, ke - ks + 1);
                    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

                    if (key == "enabledmod")
                    {
                        // Preserve inline comment if present
                        size_t commentPos = line.find(';', eq + 1);
                        if (commentPos != std::string::npos)
                        {
                            line = std::string("EnabledMod = ") + (enabled ? "1           " : "0           ") + line.substr(commentPos);
                        }
                        else
                        {
                            line = std::string("EnabledMod = ") + (enabled ? "1" : "0");
                        }
                        updated = true;
                        break;
                    }
                }
            }
        }

        if (!updated)
            return WritePrivateProfileStringA("Base", "EnabledMod", enabled ? "1" : "0", path.c_str()) != 0;

        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        for (const auto& l : lines)
            out << l << "\r\n";
        return out.good();
    }

    std::string GetGrassIniFallbackPath(HMODULE hGrass)
    {
        if (hGrass)
        {
            char modPath[MAX_PATH] = { 0 };
            if (GetModuleFileNameA(hGrass, modPath, MAX_PATH) > 0)
            {
                char* slash = strrchr(modPath, '\\');
                if (slash)
                {
                    *(slash + 1) = '\0';
                    return std::string(modPath) + "EnhancedGrass.ini";
                }
            }
        }
        return "";
    }

    bool IsGrassModAvailable()
    {
        return GetModuleHandleA("EnhancedGrass.asi") != nullptr;
    }

    bool IsGrassModEnabled()
    {
        HMODULE hGrass = GetModuleHandleA("EnhancedGrass.asi");
        if (!hGrass) return false;

        using IsEnabledFn = bool(*)();
        auto fn = reinterpret_cast<IsEnabledFn>(GetProcAddress(hGrass, "Moduri_IsGrassEnabled"));
        if (fn) return fn();

        std::string ini = GetGrassIniFallbackPath(hGrass);
        if (!ini.empty())
            return GetPrivateProfileIntA("Settings", "grassEnabled", 1, ini.c_str()) != 0;
        return true;
    }

    bool SetGrassModEnabled(bool enabled)
    {
        HMODULE hGrass = GetModuleHandleA("EnhancedGrass.asi");
        if (!hGrass) return false;

        using SetEnabledFn = void(*)(bool);
        auto fn = reinterpret_cast<SetEnabledFn>(GetProcAddress(hGrass, "Moduri_SetGrassEnabled"));
        if (fn)
        {
            fn(enabled);
            return true;
        }

        std::string ini = GetGrassIniFallbackPath(hGrass);
        if (!ini.empty())
        {
            WritePrivateProfileStringA("Settings", "grassEnabled", enabled ? "1" : "0", ini.c_str());
            return true;
        }
        return false;
    }

    bool IsSnowTrailsAvailable()
    {
        return GetModuleHandleA("SnowTrails.asi") != nullptr;
    }

    bool IsSnowTrailsEnabled()
    {
        HMODULE hSt = GetModuleHandleA("SnowTrails.asi");
        if (!hSt) return false;
        using IsEnabledFn = bool(__cdecl*)();
        if (auto fn = reinterpret_cast<IsEnabledFn>(GetProcAddress(hSt, "Moduri_SnowTrailsEnabled")))
            return fn();
        return false;
    }

    bool SetSnowTrailsEnabled(bool enabled)
    {
        HMODULE hSt = GetModuleHandleA("SnowTrails.asi");
        if (!hSt) return false;
        using SetEnabledFn = bool(__cdecl*)(bool);
        if (auto fn = reinterpret_cast<SetEnabledFn>(GetProcAddress(hSt, "Moduri_SetSnowTrailsEnabled")))
            return fn(enabled);
        return false;
    }

    std::wstring GetModManagerIniPathW()
    {
        HMODULE hSelf = nullptr;
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&GetModManagerIniPathW),
            &hSelf);
        if (hSelf)
        {
            wchar_t modPath[MAX_PATH] = { 0 };
            if (GetModuleFileNameW(hSelf, modPath, MAX_PATH) > 0)
            {
                wchar_t* slash = wcsrchr(modPath, L'\\');
                if (slash)
                {
                    *(slash + 1) = L'\0';
                    return std::wstring(modPath) + L"ModManager.ini";
                }
            }
        }
        return GetGameRootDirW() + L"modloader\\ASI mods (by moduri.ro)\\ModManager\\ModManager.ini";
    }

    std::wstring GetProperShadersSettingsDirW()
    {
        std::wstring baseIni = GetProperShadersBaseIniPathW();
        if (baseIni.empty()) return L"";
        size_t pos = baseIni.find_last_of(L"\\/");
        if (pos == std::wstring::npos) return L"";
        return baseIni.substr(0, pos + 1);
    }

    std::string ReadProperShadersIniValue(const std::wstring& path, const char* section, const char* key, const char* defVal)
    {
        if (path.empty()) return defVal ? defVal : "";
        std::ifstream in(path);
        if (!in.is_open()) return defVal ? defVal : "";

        std::string targetSec = section ? section : "";
        std::string targetKey = key ? key : "";
        for (char& c : targetSec) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : targetKey) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        bool inSec = false;
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            std::string trimmed = line.substr(first);
            if (trimmed[0] == ';' || trimmed[0] == '#') continue;

            if (trimmed[0] == '[')
            {
                size_t close = trimmed.find(']');
                if (close != std::string::npos)
                {
                    std::string sec = trimmed.substr(1, close - 1);
                    for (char& c : sec) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    inSec = (sec == targetSec);
                }
                continue;
            }

            if (inSec)
            {
                size_t eq = trimmed.find('=');
                if (eq != std::string::npos)
                {
                    std::string k = trimmed.substr(0, eq);
                    size_t ke = k.find_last_not_of(" \t");
                    if (ke != std::string::npos) k = k.substr(0, ke + 1);
                    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (k == targetKey)
                    {
                        std::string v = trimmed.substr(eq + 1);
                        size_t semi = v.find(';');
                        if (semi != std::string::npos) v = v.substr(0, semi);
                        size_t vs = v.find_first_not_of(" \t");
                        size_t ve = v.find_last_not_of(" \t");
                        if (vs != std::string::npos) return v.substr(vs, ve - vs + 1);
                        return "";
                    }
                }
            }
        }
        return defVal ? defVal : "";
    }

    void ClearReadOnlyAttrW(const std::wstring& path)
    {
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
            SetFileAttributesW(path.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }

    bool UpdateProperShadersIniKey(const std::wstring& path, const char* section, const char* key, const char* newVal)
    {
        if (path.empty() || !section || !key || !newVal) return false;
        std::vector<std::string> lines;
        {
            std::ifstream in(path);
            if (!in.is_open()) return false;
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lines.push_back(line);
            }
        }

        std::string targetSec = section;
        std::string targetKey = key;
        for (char& c : targetSec) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : targetKey) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        bool inSec = false;
        bool updated = false;
        for (auto& line : lines)
        {
            size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos) continue;
            std::string trimmed = line.substr(first);
            if (trimmed[0] == ';' || trimmed[0] == '#') continue;

            if (trimmed[0] == '[')
            {
                size_t close = trimmed.find(']');
                if (close != std::string::npos)
                {
                    std::string sec = trimmed.substr(1, close - 1);
                    for (char& c : sec) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    inSec = (sec == targetSec);
                }
                continue;
            }

            if (inSec)
            {
                size_t eq = line.find('=');
                if (eq != std::string::npos)
                {
                    std::string k = line.substr(0, eq);
                    size_t ks = k.find_first_not_of(" \t");
                    size_t ke = k.find_last_not_of(" \t");
                    if (ks != std::string::npos) k = k.substr(ks, ke - ks + 1);
                    std::string kLow = k;
                    for (char& c : kLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (kLow == targetKey)
                    {
                        size_t commentPos = line.find(';', eq + 1);
                        if (commentPos != std::string::npos)
                        {
                            std::string prefix = k + " = " + newVal;
                            size_t pad = (commentPos > prefix.size()) ? (commentPos - prefix.size()) : 1;
                            line = prefix + std::string(pad, ' ') + line.substr(commentPos);
                        }
                        else
                        {
                            line = k + " = " + newVal;
                        }
                        updated = true;
                        break;
                    }
                }
            }
        }

        if (!updated) return false;
        ClearReadOnlyAttrW(path);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        for (const auto& l : lines)
            out << l << "\r\n";
        return out.good();
    }

    bool HasProperShadersSnowSupport()
    {
        const std::wstring dir = GetProperShadersSettingsDirW();
        if (dir.empty()) return false;
        const std::wstring extrasPath = dir + L"ProperShaders - Extras.ini";
        std::ifstream in(extrasPath);
        if (!in.is_open()) return false;
        std::string line;
        while (std::getline(in, line))
        {
            if (line.find("[SnowCoverage]") != std::string::npos)
                return true;
        }
        return false;
    }

    void TriggerProperShadersReload()
    {
        // ProperShaders.asi polls CCheat::m_CheatString (0x00969110) for "DLRSP" (reversed "PSRLD") every frame
        if (GetModuleHandleA("ProperShaders.asi") != nullptr)
        {
            char* cheatBuf = reinterpret_cast<char*>(0x00969110);
            memcpy(cheatBuf, "DLRSP", 5);
        }
    }

    void SaveModManagerSeasonIni()
    {
        const std::wstring mmIni = GetModManagerIniPathW();
        if (mmIni.empty()) return;
        ClearReadOnlyAttrW(mmIni);
        std::ofstream out(mmIni, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        out << "[Season]\r\n"
            << "GrassBeforeWinter=" << (g_grassBeforeWinter ? 1 : 0) << "\r\n"
            << "DrawDistBeforeWinter=" << g_drawDistBeforeWinter << "\r\n"
            << "WinterHudMap=" << (g_winterHudMap ? 1 : 0) << "\r\n"
            << "WinterDecor=" << (g_winterDecorEnabled ? 1 : 0) << "\r\n"
            << "PrevFistStyle=" << g_prevFistStyle << "\r\n"
            << "PrevMascotStyle=" << g_prevMascotStyle << "\r\n"
            << "PrevMapStyle=" << g_prevMapStyle << "\r\n"
            << "PrevMinimapStyle=" << g_prevMinimapStyle << "\r\n";
    }

    void LoadModManagerSeasonIni()
    {
        const std::wstring mmIni = GetModManagerIniPathW();
        if (mmIni.empty()) return;
        g_grassBeforeWinter = (ReadProperShadersIniValue(mmIni, "Season", "GrassBeforeWinter", "1") != "0");
        g_drawDistBeforeWinter = (std::clamp)(atoi(ReadProperShadersIniValue(mmIni, "Season", "DrawDistBeforeWinter", "10").c_str()), 0, 100);
        g_winterHudMap      = (ReadProperShadersIniValue(mmIni, "Season", "WinterHudMap",      "1") != "0");
        g_winterDecorEnabled = (ReadProperShadersIniValue(mmIni, "Season", "WinterDecor",      "1") != "0");
        g_prevFistStyle     = atoi(ReadProperShadersIniValue(mmIni, "Season", "PrevFistStyle",    "0").c_str());
        g_prevMascotStyle   = atoi(ReadProperShadersIniValue(mmIni, "Season", "PrevMascotStyle",  "0").c_str());
        g_prevMapStyle      = atoi(ReadProperShadersIniValue(mmIni, "Season", "PrevMapStyle",     "4").c_str());
        g_prevMinimapStyle  = atoi(ReadProperShadersIniValue(mmIni, "Season", "PrevMinimapStyle", "3").c_str());
    }

    void SyncWinterThemeToMods(bool active)
    {
        using GetStyleFn = int(*)();
        using SetStyleFn = void(*)(int);

        struct ModWinterBinding
        {
            const char* dll;
            const char* getFn;
            const char* setFn;
            int*        savedVal;
            int         winterStyle;
            int         fallbackSummer;
        };
        const ModWinterBinding bindings[] = {
            { "CardHUD.asi",           "Moduri_GetFistStyle",      "Moduri_SetFistStyle",      &g_prevFistStyle,    6, 0 },
            { "CardHUD.asi",           "Moduri_GetRpgMascotStyle", "Moduri_SetRpgMascotStyle", &g_prevMascotStyle,  6, 0 },
            { "MapaPeM.asi",           "Moduri_GetMapStyle",       "Moduri_SetMapStyle",       &g_prevMapStyle,     7, 4 },
            { "DefinitiveMinimap.asi", "Moduri_GetMinimapStyle",   "Moduri_SetMinimapStyle",   &g_prevMinimapStyle, 6, 3 }
        };

        bool savedChanged = false;
        for (const auto& b : bindings)
        {
            HMODULE hMod = GetModuleHandleA(b.dll);
            if (!hMod) continue;
            auto getFn = reinterpret_cast<GetStyleFn>(GetProcAddress(hMod, b.getFn));
            auto setFn = reinterpret_cast<SetStyleFn>(GetProcAddress(hMod, b.setFn));
            if (!setFn) continue;

            if (active)
            {
                if (getFn)
                {
                    const int cur = getFn();
                    if (cur != b.winterStyle)
                    {
                        *b.savedVal = cur;
                        savedChanged = true;
                    }
                }
                setFn(b.winterStyle);
            }
            else
            {
                const int cur = getFn ? getFn() : b.winterStyle;
                // Only restore if still on Winter style (respect user's manual change in /hudmod /map /minimap)
                if (cur == b.winterStyle)
                {
                    const int prev = *b.savedVal;
                    setFn((prev == b.winterStyle) ? b.fallbackSummer : prev);
                }
            }
        }
        if (savedChanged)
            SaveModManagerSeasonIni();
    }

    void SyncSeasonStateFromIni()
    {
        g_psSnowSupported = HasProperShadersSnowSupport();
        LoadModManagerSeasonIni();

        const std::wstring dir = GetProperShadersSettingsDirW();
        if (!dir.empty() && g_psSnowSupported)
        {
            const std::wstring extrasIni = dir + L"ProperShaders - Extras.ini";

            const bool covOn     = (ReadProperShadersIniValue(extrasIni, "SnowCoverage", "Enabled", "0") != "0");
            const bool fallOn    = (ReadProperShadersIniValue(extrasIni, "Snowfall", "Enabled", "0") != "0");
            g_winterActive       = covOn || fallOn;
            g_snowfallEnabled    = !g_winterActive || fallOn;
            g_parkedCarsSnow     = (ReadProperShadersIniValue(extrasIni, "SnowCoverage", "ParkedCars", "1") != "0");
        }
        g_seasonStateSynced = true;
    }

    HMODULE GetSampFixesModule()
    {
        HMODULE h = GetModuleHandleA("SampFixes.asi");
        return h ? h : GetModuleHandleA("SampFixes");
    }

    bool IsDrawDistanceAvailable()
    {
        HMODULE h = GetSampFixesModule();
        return h && GetProcAddress(h, "Moduri_GetDrawDistance") && GetProcAddress(h, "Moduri_SetDrawDistance");
    }

    int GetDrawDistancePercent()
    {
        if (HMODULE h = GetSampFixesModule())
        {
            using GetFn = int(__cdecl*)();
            if (auto fn = reinterpret_cast<GetFn>(GetProcAddress(h, "Moduri_GetDrawDistance")))
                return (std::clamp)(fn(), 0, 100);
        }
        return 0;
    }

    bool SetDrawDistancePercent(int pct)
    {
        if (HMODULE h = GetSampFixesModule())
        {
            using SetFn = void(__cdecl*)(int);
            if (auto fn = reinterpret_cast<SetFn>(GetProcAddress(h, "Moduri_SetDrawDistance")))
            {
                fn((std::clamp)(pct, 0, 100));
                return true;
            }
        }
        return false;
    }

    bool ApplySeasonSettings(bool winter, const char* toastMsg = nullptr, bool announceChat = false)
    {
        const std::wstring dir = GetProperShadersSettingsDirW();
        if (!g_seasonStateSynced)
            SyncSeasonStateFromIni();

        if (dir.empty() || !HasProperShadersSnowSupport())
        {
            ShowToast("Requires Proper Shaders 12-26+");
            return false;
        }

        const std::wstring extrasIni = dir + L"ProperShaders - Extras.ini";
        const std::wstring lightIni  = dir + L"ProperShaders - Lighting.ini";

        bool savedOk = false;
        if (winter)
        {
            const bool covOk  = UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "Enabled", "1");
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "Amount", "0.50");
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "UseSkylightMask", "0");
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "ParkedCars", g_parkedCarsSnow ? "1" : "0");
            UpdateProperShadersIniKey(extrasIni, "Snowfall", "UseSkylightMask", "0");
            const bool fallOk = UpdateProperShadersIniKey(extrasIni, "Snowfall", "Enabled", g_snowfallEnabled ? "1" : "0");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "Enabled", "0");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "CellsXY", "16");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "CellsZ", "8");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "DirectionsPerFrame", "1");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "HeightFieldResolution", "256");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "HeightFieldRefreshDistance", "160.0");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "MarchSteps", "4");
            savedOk = covOk && fallOk;
            if (savedOk && !g_winterActive && IsGrassModAvailable())
            {
                // A manual Grass override survives edits within the same season.
                g_grassBeforeWinter = IsGrassModEnabled();
                SetGrassModEnabled(false);
            }
            if (savedOk && !g_winterActive && IsDrawDistanceAvailable())
            {
                // Auto-disable Draw Distance in Winter to preserve FPS; user can still re-enable it manually.
                g_drawDistBeforeWinter = GetDrawDistancePercent();
                if (g_drawDistBeforeWinter > 0)
                    SetDrawDistancePercent(0);
            }
        }
        else
        {
            const bool covOk  = UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "Enabled", "0");
            const bool fallOk = UpdateProperShadersIniKey(extrasIni, "Snowfall", "Enabled", "0");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "Enabled", "0");
            savedOk = covOk && fallOk;

            if (savedOk && g_winterActive && IsGrassModAvailable())
                SetGrassModEnabled(g_grassBeforeWinter);
            if (savedOk && g_winterActive && IsDrawDistanceAvailable() && g_drawDistBeforeWinter > 0)
                SetDrawDistancePercent(g_drawDistBeforeWinter);
        }

        if (!savedOk)
        {
            ShowToast("Save failed");
            if (announceChat)
            {
                SampUtils::AddChatMessage(
                    ModuriNav::Romanian()
                        ? "{FF505E}[moduri.ro] {E8E8F0}Nu s-a putut salva setarea de iarna. Muta folderul GTA SA din Program Files / OneDrive si debifeaza Read-only."
                        : "{FF505E}[moduri.ro] {E8E8F0}Could not save season settings. Move GTA SA out of Program Files / OneDrive and check folder write permissions.",
                    0xFFFFFFFF);
            }
            return false;
        }

        SaveModManagerSeasonIni();
        g_winterActive = winter;
        if (!winter) g_snowfallEnabled = true;
        SyncWinterThemeToMods(winter && g_winterHudMap);
        TriggerProperShadersReload();
        if (toastMsg)
            ShowToast(toastMsg);
        if (announceChat)
        {
            if (winter)
                SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {38BDF8}Winter Mode ON {E8E8F0}- Use {38BDF8}/snow on/off {E8E8F0}for snowfall or {38BDF8}/snow {E8E8F0}for options.", 0xFFFFFFFF);
            else
                SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {F59E0B}Summer Mode ON {E8E8F0}- Classic Los Santos restored. Use {38BDF8}/snow {E8E8F0}for Winter.", 0xFFFFFFFF);
        }
        return true;
    }

    void ReleaseSeasonTextures()
    {
        if (g_pSummerTex) { g_pSummerTex->Release(); g_pSummerTex = nullptr; }
        if (g_pWinterTex) { g_pWinterTex->Release(); g_pWinterTex = nullptr; }
        g_texDevice = nullptr;
    }

    void EnsureSeasonTextures(IDirect3DDevice9* pDevice)
    {
        if (!pDevice) return;
        if (g_texDevice != pDevice)
            ReleaseSeasonTextures();
        g_texDevice = pDevice;

        if (!g_pSummerTex)
        {
            D3DXCreateTextureFromFileInMemoryEx(
                pDevice, kSeasonSummerJpg, sizeof(kSeasonSummerJpg),
                D3DX_DEFAULT, D3DX_DEFAULT, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                D3DX_FILTER_LINEAR, D3DX_FILTER_NONE, 0, nullptr, nullptr, &g_pSummerTex);
        }
        if (!g_pWinterTex)
        {
            D3DXCreateTextureFromFileInMemoryEx(
                pDevice, kSeasonWinterJpg, sizeof(kSeasonWinterJpg),
                D3DX_DEFAULT, D3DX_DEFAULT, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                D3DX_FILTER_LINEAR, D3DX_FILTER_NONE, 0, nullptr, nullptr, &g_pWinterTex);
        }
    }

    void ReleaseFonts()
    {
        if (g_pFont)      { g_pFont->Release();      g_pFont = nullptr; }
        if (g_pTitleFont) { g_pTitleFont->Release(); g_pTitleFont = nullptr; }
        if (g_pSmallFont) { g_pSmallFont->Release(); g_pSmallFont = nullptr; }
        g_fontDevice = nullptr;
        g_curFontH = 0;
        ReleaseSeasonTextures();
    }

    void EnsureFonts(IDirect3DDevice9* pDevice, float uiScale)
    {
        if (!pDevice) return;

        if (!g_fontRegistered)
        {
            g_fontRegistered = ModuriFont::EnsureInterLoaded();
        }

        const int targetMainH  = std::clamp(static_cast<int>(ModuriNav::MainFont * uiScale + 0.5f), 13, 70);
        const int targetTitleH = std::clamp(static_cast<int>(ModuriNav::HeadingFont * uiScale + 0.5f), 15, 80);
        const int targetSmallH = std::clamp(static_cast<int>(ModuriNav::CaptionFont * uiScale + 0.5f), 11, 60);

        if ((g_pFont && g_curFontH != targetMainH) || (g_fontDevice && g_fontDevice != pDevice))
            ReleaseFonts();

        g_fontDevice = pDevice;
        g_curFontH = targetMainH;

        const char* face = g_fontRegistered ? "Inter" : "Segoe UI";
        auto mkFont = [&](int h, UINT w, ID3DXFont** out) {
            if (*out) return;
            D3DXCreateFontA(pDevice, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face, out);
            if (!*out)
                D3DXCreateFontA(pDevice, h, 0, w, 1, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "Segoe UI", out);
        };

        mkFont(targetMainH, FW_NORMAL, &g_pFont);
        mkFont(targetTitleH, FW_SEMIBOLD, &g_pTitleFont);
        mkFont(targetSmallH, FW_NORMAL, &g_pSmallFont);
    }

    void DrawModIconByType(IDirect3DDevice9* pDevice, int iconType, float cx, float cy, DWORD col)
    {
        if (iconType == 0)      MenuIcons::DrawIconHUD(pDevice, cx, cy, col);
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
        else if (iconType == 11) MenuIcons::DrawIconPets(pDevice, cx, cy, col);
    }

    std::string TruncateTextToWidth(ID3DXFont* pFont, const std::string& source, float maxW)
    {
        const std::string text=ModuriNav::Label(source.c_str());
        if (!pFont || text.empty() || maxW <= 8.0f)
            return text;

        RECT rc = { 0, 0, 0, 0 };
        ModuriNav::Text(pFont,nullptr, text.c_str(), -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        if (static_cast<float>(rc.right - rc.left) <= maxW)
            return text;

        std::string trimmed = text;
        while (trimmed.size() > 1)
        {
            trimmed.pop_back();
            std::string candidate = trimmed + "...";
            RECT rcTry = { 0, 0, 0, 0 };
            ModuriNav::Text(pFont,nullptr, candidate.c_str(), -1, &rcTry, DT_CALCRECT | DT_SINGLELINE, 0);
            if (static_cast<float>(rcTry.right - rcTry.left) <= maxW)
                return candidate;
        }
        return "...";
    }

    bool DrawModToggleRow(IDirect3DDevice9* pDevice, ID3DXFont* pFont, ID3DXFont* pSmallFont,
                          const ManagedModEntry& entry,
                          float x, float y, float w, float h, float mouseX, float mouseY,
                          bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const bool pending = (entry.enabled != entry.initialEnabled);

        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74)
                                     : (pending ? D3DCOLOR_ARGB(140, 245, 158, 11) : COL_BORDER);
        const float rad = 3.0f * uiScale;

        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hovered);

        // Toggle switch pill on right
        const float swW = 38.0f * uiScale;
        const float swH = 20.0f * uiScale;
        const float swX = x + w - swW - 12.0f * uiScale;
        const float swY = y + (h - swH) * 0.5f;
        const float swRad = swH * 0.5f;

        const DWORD pillBg = entry.enabled ? COL_PURPLE : D3DCOLOR_ARGB(255, 24, 24, 34);
        DrawUtils::DrawRoundedRect(pDevice, swX, swY, swW, swH, swRad, pillBg);
        DrawUtils::DrawRoundedBorder(pDevice, swX, swY, swW, swH, swRad, 1.0f * uiScale, entry.enabled ? COL_PURPLE : COL_BORDER);

        const float dotSz = swH - 4.0f * uiScale;
        const float dotX = entry.enabled ? (swX + swW - dotSz - 2.0f * uiScale) : (swX + 2.0f * uiScale);
        const float dotY = swY + 2.0f * uiScale;
        DrawUtils::DrawRoundedRect(pDevice, dotX, dotY, dotSz, dotSz, dotSz * 0.5f, 0xFFFFFFFF);

        // Optional "RESTART" badge when toggled differently from startup state
        float textRight = swX - 8.0f * uiScale;
        if (pending && pSmallFont)
        {
            const float tagW = 54.0f * uiScale;
            const float tagH = 18.0f * uiScale;
            const float tagX = swX - tagW - 8.0f * uiScale;
            const float tagY = y + (h - tagH) * 0.5f;
            DrawUtils::DrawRoundedRect(pDevice, tagX, tagY, tagW, tagH, 3.0f * uiScale, D3DCOLOR_ARGB(38, 245, 158, 11));
            DrawUtils::DrawRoundedBorder(pDevice, tagX, tagY, tagW, tagH, 3.0f * uiScale, 1.0f * uiScale, D3DCOLOR_ARGB(140, 245, 158, 11));
            RECT rcTag = { static_cast<LONG>(tagX), static_cast<LONG>(tagY), static_cast<LONG>(tagX + tagW), static_cast<LONG>(tagY + tagH) };
            ModuriNav::Text(pSmallFont,nullptr, "RESTART", -1, &rcTag, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_AMBER);
            textRight = tagX - 8.0f * uiScale;
        }

        // Folder name label (manual width-measured truncation; never pass DT_END_ELLIPSIS to ID3DXFont!)
        const float textLeft = x + 14.0f * uiScale;
        const float maxTextW = (std::max)(24.0f * uiScale, textRight - textLeft);
        RECT rcName = {
            static_cast<LONG>(textLeft),
            static_cast<LONG>(y),
            static_cast<LONG>(textLeft + maxTextW),
            static_cast<LONG>(y + h)
        };
        if (pFont)
        {
            const std::string displayName = TruncateTextToWidth(pFont, entry.folderName, maxTextW);
            ModuriNav::Text(pFont,nullptr, displayName.c_str(), -1, &rcName,
                             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP,
                             entry.enabled ? COL_TEXT : COL_MUTED);
        }

        return hovered && uiClicked;
    }

    bool DrawSnowyButton(IDirect3DDevice9* pDevice, ID3DXFont* pFont, const char* text,
                         float x, float y, float w, float h, float mouseX, float mouseY,
                         bool lmbDown, bool uiClicked, float uiScale)
    {
        const bool hovered = (mouseX >= x && mouseX <= x + w && mouseY >= y && mouseY <= y + h);
        const DWORD bgCol = (hovered && lmbDown) ? COL_BTN_ACT : (hovered ? COL_BTN_H : COL_BTN);
        const DWORD borCol = hovered ? D3DCOLOR_ARGB(255, 52, 54, 74) : COL_BORDER;
        const float rad = 3.0f * uiScale;

        ModuriNav::SettingsRows::line(pDevice,x,y,w,h,hovered);

        if (pFont && text)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            ModuriNav::Text(pFont,nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hovered ? COL_TEXT : COL_TEXT2);
        }
        return hovered && uiClicked;
    }

    void DrawPagerRow(IDirect3DDevice9* pDevice, ID3DXFont* pSmallFont,
                      float x, float y, float w, float h,
                      int& page, int totalPages,
                      float mouseX, float mouseY, bool uiDown, bool uiClicked, float uiScale)
    {
        const float btnW = 72.0f * uiScale;
        if (DrawSnowyButton(pDevice, pSmallFont, "< Prev", x, y, btnW, h, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            if (page > 0) --page;
        }
        if (DrawSnowyButton(pDevice, pSmallFont, "Next >", x + w - btnW, y, btnW, h, mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            if (page + 1 < totalPages) ++page;
        }

        char buf[32];
        sprintf_s(buf, "Page %d / %d", page + 1, totalPages);
        RECT rc = { static_cast<LONG>(x + btnW), static_cast<LONG>(y), static_cast<LONG>(x + w - btnW), static_cast<LONG>(y + h) };
        if (pSmallFont)
            ModuriNav::Text(pSmallFont,nullptr, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
    }

    void CmdModManager(const char*)
    {
        if (SettingsMenu::IsOpen() && !g_winterView && !g_drawDistView)
        {
            SettingsMenu::Close();
        }
        else
        {
            g_lowFpsView = false;
            g_fixesView = false;
            g_winterView = false;
            g_drawDistView = false;
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::ModManager);
            SettingsMenu::Open();
        }
    }

    // Restore only within this game session. Never keep a function pointer to another ASI.
    using Page = ModuriNav::ModuriTab;
    Page lastPage = Page::ModManager;
    std::string lastPlugin;
    bool lastWinter = false;

    bool RestoreLastPage()
    {
        if (lastWinter || lastPlugin == "drawdist") return false;
        if (lastPage != Page::Count)
            return lastPage != Page::ModManager &&
                ModuriNav::SwitchTo(lastPage, Page::Count, nullptr, -1, -1);

        ModuriNav::DynamicModEntry plugins[16]{};
        int count = ModuriNav::GetDynamicMods(plugins, 16);
        for (int i=0; i<count; ++i) {
            const auto* info = plugins[i].info;
            if (info && info->id && lastPlugin == info->id)
                return ModuriNav::SwitchToDynamic(&plugins[i], nullptr, -1, -1);
        }
        return false;
    }

    void CmdMods(const char*)
    {
        if (SettingsMenu::IsOpen() || ModuriNav::IsAnyMenuOpen(ModuriNav::ModuriTab::ModManager))
        {
            SettingsMenu::Close();
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::ModManager);
        }
        else
        {
            if (RestoreLastPage()) return;
            g_lowFpsView = false;
            g_fixesView = false;
            g_winterView = lastWinter;
            g_drawDistView = (!lastWinter && lastPlugin == "drawdist");
            SettingsMenu::Open();
        }
    }

    void CmdSnow(const char* params)
    {
        if (params)
        {
            std::string arg(params);
            size_t s = arg.find_first_not_of(" \t\r\n");
            if (s != std::string::npos)
            {
                size_t e = arg.find_last_not_of(" \t\r\n");
                arg = arg.substr(s, e - s + 1);
                for (char& c : arg) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

                if (arg == "on" || arg == "1" || arg == "off" || arg == "0" || arg == "toggle")
                {
                    if (!g_seasonStateSynced)
                        SyncSeasonStateFromIni();
                    if (!g_winterActive)
                    {
                        ShowToast("Enable Winter in /snow first");
                        SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {F59E0B}Winter is OFF {E8E8F0}- Enable Winter first via {38BDF8}/snow {E8E8F0}before {38BDF8}/snow on{E8E8F0}.", 0xFFFFFFFF);
                        return;
                    }
                    const bool nextSnow = (arg == "toggle") ? !g_snowfallEnabled : (arg == "on" || arg == "1");
                    g_snowfallEnabled = nextSnow;
                    ApplySeasonSettings(true, nextSnow ? "Falling snow ON" : "Falling snow OFF", false);
                    if (nextSnow)
                    {
                        SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {38BDF8}Falling Snow ON {E8E8F0}- Use {38BDF8}/snow off {E8E8F0}to stop snowing.", 0xFFFFFFFF);
                        SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {E8E8F0}Tip: use {38BDF8}/setw 0 {E8E8F0}or {38BDF8}/setw 2 {E8E8F0}for calm, slow-falling snow.", 0xFFFFFFFF);
                    }
                    else
                        SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {9A9AB0}Falling Snow OFF {E8E8F0}- Use {38BDF8}/snow on {E8E8F0}to turn snowing on.", 0xFFFFFFFF);
                    return;
                }
            }
        }

        if (SettingsMenu::IsOpen() && g_winterView)
        {
            SettingsMenu::Close();
        }
        else
        {
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::ModManager);
            g_lowFpsView = false;
            g_fixesView = false;
            g_winterView = true;
            g_drawDistView = false;
            SettingsMenu::Open();
        }
    }

    void TryRegisterSampCommand()
    {
        if (g_sampCmdRegistered || !SampUtils::IsSampAvailable())
            return;

        if (SampUtils::RegisterChatCommand("commands", CmdModManager))
        {
            SampUtils::RegisterChatCommand("comenzi", CmdModManager);
            SampUtils::RegisterChatCommand("modmanager", CmdModManager);
            SampUtils::RegisterChatCommand("mods", CmdMods);
            SampUtils::RegisterChatCommand("moduri", CmdMods);
            SampUtils::RegisterChatCommand("snow", CmdSnow);
            SampUtils::RegisterChatCommand("winter", CmdSnow);
            SampUtils::RegisterChatCommand("season", CmdSnow);
            SampUtils::RegisterChatCommand("iarna", CmdSnow);
            g_sampCmdRegistered = true;
        }
    }
}

void SettingsMenu::Initialize()
{
    ModuriNav::Romanian(); // Seed the shared language before any menu opens.
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
    SampUtils::SetMenuChatHidden(false);
    if (g_isOpen)
    {
        SampUtils::ToggleCursor(false);
        SampUtils::FreezeGameControls(false);
    }
    ReleaseFonts();
    g_isOpen = false;
}

void SettingsMenu::RecordFpsFrame()
{
    static LARGE_INTEGER s_freq = { 0 };
    static LONGLONG s_lastDisplayTick = 0;
    static std::deque<LONGLONG> s_frameTicks;

    if (s_freq.QuadPart == 0)
        QueryPerformanceFrequency(&s_freq);

    LARGE_INTEGER curTime;
    QueryPerformanceCounter(&curTime);
    const LONGLONG now = curTime.QuadPart;

    // Reset history after pauses, loading screens, or alt-tab stalls (> 1.5s gap)
    if (!s_frameTicks.empty())
    {
        const double gapSec = static_cast<double>(now - s_frameTicks.back()) / static_cast<double>(s_freq.QuadPart);
        if (gapSec > 1.5)
        {
            s_frameTicks.clear();
            s_lastDisplayTick = 0;
        }
    }

    s_frameTicks.push_back(now);

    const LONGLONG windowTicks = s_freq.QuadPart;
    while (s_frameTicks.size() > 2 && (now - s_frameTicks.front()) > windowTicks)
    {
        s_frameTicks.pop_front();
    }

    const double sinceDisplay = (s_lastDisplayTick == 0)
        ? 1.0
        : static_cast<double>(now - s_lastDisplayTick) / static_cast<double>(s_freq.QuadPart);

    if (sinceDisplay >= 0.25 && s_frameTicks.size() >= 2)
    {
        const double span = static_cast<double>(s_frameTicks.back() - s_frameTicks.front()) / static_cast<double>(s_freq.QuadPart);
        const double minSpan = (s_lastDisplayTick == 0) ? 0.10 : 0.20;
        if (span >= minSpan)
        {
            int fps = static_cast<int>(std::round(static_cast<double>(s_frameTicks.size() - 1) / span));
            g_currentFps = std::clamp(fps, 0, 999);
            s_lastDisplayTick = now;
        }
    }
}

static IDirect3DStateBlock9* g_pMenuSB = nullptr;
static IDirect3DDevice9*     g_menuSbDev = nullptr;
static ID3DXSprite*          g_pTextSprite = nullptr;
static IDirect3DDevice9*     g_textSpriteDev = nullptr;

extern "C" __declspec(dllexport) ID3DXSprite* __cdecl Moduri_GetSharedTextSprite(IDirect3DDevice9* pDevice)
{
    if (!pDevice) return nullptr;
    if (g_pTextSprite && g_textSpriteDev != pDevice)
    {
        g_pTextSprite->Release();
        g_pTextSprite = nullptr;
        g_textSpriteDev = nullptr;
    }
    if (!g_pTextSprite)
    {
        if (SUCCEEDED(D3DXCreateSprite(pDevice, &g_pTextSprite)) && g_pTextSprite)
            g_textSpriteDev = pDevice;
    }
    return g_pTextSprite;
}

void SettingsMenu::OnLostDevice()
{
    if (g_pMenuSB) { g_pMenuSB->Release(); g_pMenuSB = nullptr; }
    g_menuSbDev = nullptr;
    if (g_pTextSprite) g_pTextSprite->OnLostDevice();
    if (g_pFont)      g_pFont->OnLostDevice();
    if (g_pTitleFont) g_pTitleFont->OnLostDevice();
    if (g_pSmallFont) g_pSmallFont->OnLostDevice();
}

void SettingsMenu::OnResetDevice()
{
    if (g_pTextSprite) g_pTextSprite->OnResetDevice();
    if (g_pFont)      g_pFont->OnResetDevice();
    if (g_pTitleFont) g_pTitleFont->OnResetDevice();
    if (g_pSmallFont) g_pSmallFont->OnResetDevice();
}

void SettingsMenu::Toggle()
{
    if (g_isOpen) Close();
    else Open();
}

static DWORD g_lastCursorAssertTick = 0;

void SettingsMenu::Open(float x, float y)
{
    g_fpsOnOpen = g_currentFps;
    SyncSeasonStateFromIni();
    if (!g_psInitialCaptured && IsProperShadersIniAvailable())
    {
        g_psInitialEnabled = IsProperShadersEnabled();
        g_psInitialCaptured = true;
    }

    g_winPosX = (x >= 0.0f && y >= 0.0f) ? x : -1.0f;
    g_winPosY = (x >= 0.0f && y >= 0.0f) ? y : -1.0f;
    g_openTick = GetTickCount();
    g_lastCursorAssertTick = g_openTick;
    g_isOpen = true;
    g_dragging = false;
    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    if (!g_isOpen)
        return;
    // Defer chat restore by 100ms so switching to another mod tab never flashes chat.
    otherSidebarVisible = true;
    lastSidebarFrame = GetTickCount();
    g_isOpen = false;
    g_dragging = false;

    ReleaseFonts();
    SampUtils::ToggleCursor(false);
    SampUtils::FreezeGameControls(false);
}

bool SettingsMenu::IsOpen()
{
    return g_isOpen;
}

bool SettingsMenu::ShouldSuppressEscPause()
{
    return g_isOpen || (GetTickCount() < g_suppressEscUntilTick);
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

extern "C" __declspec(dllexport) void __cdecl Moduri_RememberPage(int page, const char* plugin, bool winter)
{
    if (page < 0 || page > int(Page::Count) || (plugin && !_stricmp(plugin,"camhack"))) return;
    lastPage = static_cast<Page>(page);
    lastWinter = winter;
    if (plugin) lastPlugin = plugin;
    else lastPlugin.clear();
}

extern "C" __declspec(dllexport) void Moduri_ResumeSettings(float, float)
{
    CmdMods(nullptr);
}

extern "C" __declspec(dllexport) void Moduri_OpenModManagerSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = false;
    g_winterView = false;
    g_drawDistView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenFixesAntiAfkSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = true;
    g_winterView = false;
    g_drawDistView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenLowFpsSettings(float x, float y)
{
    g_lowFpsView = true;
    g_fixesView = false;
    g_winterView = false;
    g_drawDistView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenSnowSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = false;
    g_winterView = true;
    g_drawDistView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenDrawDistanceSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = false;
    g_winterView = false;
    g_drawDistView = true;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_GetWinterDecorEnabled()
{
    if (!g_seasonStateSynced)
        SyncSeasonStateFromIni();
    return g_winterDecorEnabled;
}

extern "C" __declspec(dllexport) bool Moduri_IsLowFps()
{
    if (g_isOpen && g_lowFpsView)
        return true;
    if (g_currentFps <= 0 || g_currentFps >= LOW_FPS_THRESHOLD)
        return false;
    const bool psOn = IsProperShadersIniAvailable() && IsProperShadersEnabled();
    const bool grassOn = IsGrassModAvailable() && IsGrassModEnabled();
    const bool ddOn = IsDrawDistanceAvailable() && GetDrawDistancePercent() > 0;
    return psOn || grassOn || ddOn;
}

extern "C" __declspec(dllexport) void Moduri_CloseModManagerSettings()
{
    SettingsMenu::Close();
}

extern "C" __declspec(dllexport) bool Moduri_IsModManagerSettingsOpen()
{
    return SettingsMenu::IsOpen();
}

void SettingsMenu::Process()
{
    TryRegisterSampCommand();
    const DWORD now = GetTickCount();
    if (!g_isOpen)
        return;

    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) && (now - g_lastActionTick > 200))
    {
        g_lastActionTick = now;
        g_suppressEscUntilTick = now + 260;
        Close();
        return;
    }

    if (now - g_lastCursorAssertTick >= 500)
    {
        g_lastCursorAssertTick = now;
        SampUtils::ToggleCursor(true);
    }
    SampUtils::FreezeGameControls(true);
}

static void DrawWinterPage(IDirect3DDevice9* dev,float width,float height,float mx,float my,bool click)
{
    if (!g_seasonStateSynced) SyncSeasonStateFromIni();
    EnsureSeasonTextures(dev);
    using Tab=ModuriNav::ModuriTab;
    const float u=ModuriNav::Scale(width,height);

    const float W=width/u;
    const float rail=ModuriNav::RailWidth;
    const float end=(std::min)(740.f,W-18.f);
    const float left=rail+32, right=end-32, span=right-left;
    constexpr DWORD red=0xFFFF626B, ink=0xFFF9F8FA, dim=0xFFBEC0CA, line=0x29FFFFFF;
    auto hit=[&](float x,float y,float w,float h){
        return mx>=x*u && mx<(x+w)*u && my>=y*u && my<(y+h)*u;
    };
    auto box=[&](float x,float y,float w,float h,DWORD c){
        DrawUtils::DrawFilledBox(dev,x*u,y*u,w*u,h*u,c);
    };
    auto text=[&](ID3DXFont* font,const char* str,float x,float y,float w,float h,DWORD col,DWORD align=DT_LEFT){
        RECT r={LONG(x*u),LONG(y*u),LONG((x+w)*u),LONG((y+h)*u)};
        if(!font || !str) return;
        auto label=TruncateTextToWidth(font,str,w*u);
        ModuriNav::Text(font,nullptr,label.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_NOCLIP|align,col);
    };
    ModuriNav::Background(dev,end*u,u);
    if(ModuriNav::Sidebar(dev,g_pFont,g_pSmallFont,Tab::Count,mx,my,click,u,SettingsMenu::Close,true)) return;
    {
        const float closeW = 42.f;
        const bool closeHov = hit(end - closeW, 36.f, closeW, 50.f);
        DrawUtils::DrawIconCross(dev, (end - closeW * 0.5f) * u, 61.f * u, 6.0f * u, 1.8f * u, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && click) { SettingsMenu::Close(); return; }
    }
    text(g_pTitleFont,"Winter & snow",left,36,span*.48f,50,ink);
    text(g_pSmallFont,g_psSnowSupported?"LIVE PREVIEW":"PROPER SHADERS 12-26+ REQUIRED",
         left+span*.46f,36,span*.50f-20.f,50,g_psSnowSupported?dim:red,DT_RIGHT);
    text(g_pSmallFont,"Choose a season to switch instantly.",left,71,span,31,dim);
    const float card=(span-14)/2;
    for(int i=0;i<2;++i){
        float x=left+i*(card+14);
        bool selected=g_winterActive==(i!=0), over=hit(x,110,card,122);
        auto tex=i?g_pWinterTex:g_pSummerTex;
        box(x,110,card,122,0xFF272933);
        if(tex) DrawUtils::DrawTexturedQuad(dev,tex,x*u,110*u,card*u,122*u,selected||over?0xFFFFFFFF:0xAAEEEEEE);
        DrawUtils::DrawGradientBoxV(dev,x*u,110*u,card*u,122*u,0x10070810,0xEF070810);
        text(g_pTitleFont,i?"Winter":"Summer",x+16,172,card-110,48,ink);
        if(selected) text(g_pSmallFont,"ACTIVE",x+card-92,172,76,48,ink,DT_RIGHT);
        box(x,229,card,3,selected?red:over?ink:line);
        if(over && click && !selected){
            ApplySeasonSettings(i!=0,i?"Winter active":"Summer active",true);
        }
    }
    const ModuriNav::SettingsRows rows{dev,g_pFont,g_pSmallFont,u,left,right,mx,my,click};
    auto apply=[](){
        if(g_winterActive) ApplySeasonSettings(true,"Saved");
        else ShowToast("Ready for winter");
    };
    float bottomY = 256.f;
    HMODULE trails=GetModuleHandleA("SnowTrails.asi");
    using GetBrightness=int(__cdecl*)();
    using SetBrightness=bool(__cdecl*)(int);
    auto getBrightness=trails ? reinterpret_cast<GetBrightness>(GetProcAddress(trails,"Moduri_SnowBrightness")) : nullptr;
    auto setBrightness=trails ? reinterpret_cast<SetBrightness>(GetProcAddress(trails,"Moduri_SetSnowBrightness")) : nullptr;
    if (!g_winterActive)
    {
        RECT rcEmpty = { LONG(left * u), LONG(262 * u), LONG(right * u), LONG(316 * u) };
        if (g_pSmallFont)
            ModuriNav::Text(g_pSmallFont, nullptr, "Select Winter to enable falling snow and 3D snow in marked areas.", -1, &rcEmpty, DT_LEFT | DT_TOP | DT_WORDBREAK, dim);
        bottomY = 324.f;
    }
    else
    {
        rows.section("WINTER EFFECTS",254);
        text(g_pSmallFont,"Proper Shaders",left+span*.5f,254,span*.5f,40,dim,DT_RIGHT);
        auto toggle=[&](float y,const char* name,const char* hint,bool& value){
            if (!rows.toggle(y,name,hint,value,true,76.f)) return false;
            value=!value;
            return true;
        };
        if(toggle(298,"Falling snow","Show snowflakes while you play.",g_snowfallEnabled)) apply();
        if(toggle(374,"Parked cars","Let snow settle on parked vehicles.",g_parkedCarsSnow)) apply();
        rows.section("WORLD & INTERFACE",478);
        if(toggle(522,"Winter HUD & map","Use winter artwork on the HUD, map and minimap.",g_winterHudMap)){
            SaveModManagerSeasonIni(); SyncWinterThemeToMods(g_winterActive && g_winterHudMap); ShowToast("Saved");
        }
        if(toggle(598,"Holiday decorations","Show festive trees, lights and snowmen.",g_winterDecorEnabled)){
            SaveModManagerSeasonIni(); ShowToast("Saved");
        }
        const bool hasSnowTrails = IsSnowTrailsAvailable();
        bool snowTrailsOn = hasSnowTrails && IsSnowTrailsEnabled();
        rows.section("SNOWTRAILS",702);
        if(rows.toggle(746,"Interactive 3D snow","Footprints and tire tracks in marked areas.",snowTrailsOn,hasSnowTrails,76.f)){
            const bool next = !snowTrailsOn;
            if(SetSnowTrailsEnabled(next)) ShowToast(next ? "3D snow enabled" : "3D snow disabled");
            else ShowToast("Save failed");
        }
        const int brightness=snowTrailsOn && getBrightness && setBrightness ? getBrightness() : -1;
        if(brightness>=0){
            text(g_pSmallFont,"Snow brightness",left,834,span,26,dim);
            const char* presets[]={"Dark","Natural","Bright","Pure white"};
            const float slot=span/4.f;
            for(int i=0;i<4;++i){
                const float x=left+i*slot;
                bool selected=brightness==i,hover=hit(x,864,slot,39);
                text(g_pFont,presets[i],x,864,slot,37,selected?ink:hover?red:dim,DT_CENTER);
                box(x+5,901,slot-10,selected?3.f:1.f,selected?red:line);
                if(hover && click && !selected) ShowToast(setBrightness(i)?"Saved":"Save failed");
            }
        }
        const float tipY=brightness>=0 ? 926.f : 848.f;
        const float tipX=left+14, tipW=span-28;
        auto measureTip=[&](const char* key){
            RECT rc{};
            ModuriNav::Text(g_pSmallFont,nullptr,key,-1,&rc,DT_SINGLELINE|DT_CALCRECT,0);
            return float(rc.right-rc.left)/u;
        };
        const char* hints[]={"Snow too bright? Try warmer light","For calmer snowfall, try"};
        const char* commands[]={"/sett 19 or /sett 20","/setw 0"};
        const float widths[]={measureTip(hints[0]),measureTip(hints[1])};
        const bool stacked=widths[0]+8+measureTip(commands[0])>tipW ||
                           widths[1]+8+measureTip(commands[1])>tipW;
        const float rowH=stacked ? 44.f : 26.f;
        const float top=stacked ? tipY-16 : tipY;
        box(left,top,span,36+2*rowH,0x0FFFFFFF);
        text(g_pSmallFont,"RECOMMENDATIONS",tipX,top+4,tipW,24,dim);
        for(int i=0;i<2;++i){
            const float y=top+30+i*rowH;
            const float offset=stacked ? 0.f : widths[i]+6.f;
            text(g_pSmallFont,hints[i],tipX,y,tipW,21,ink);
            text(g_pSmallFont,commands[i],tipX+offset,y+(stacked?20.f:0.f),tipW-offset,21,red);
        }
        bottomY=top+44+2*rowH;
    }
    const float btnGap = 14.f, btnW = (span - btnGap) * 0.5f, btnH = 50.f;
    if (DrawSnowyButton(dev, g_pFont, "Reset to Defaults", left * u, bottomY * u, btnW * u, btnH * u, mx, my, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, click, u))
    {
        g_snowfallEnabled    = true;
        g_parkedCarsSnow     = true;
        g_winterHudMap       = true;
        g_winterDecorEnabled = true;
        if (IsSnowTrailsAvailable()) SetSnowTrailsEnabled(true);
        bool resetBrightness=!setBrightness || setBrightness(1);
        if (g_winterActive && IsGrassModAvailable()) SetGrassModEnabled(false);
        ApplySeasonSettings(g_winterActive, resetBrightness ? "Reset!" : "Save failed");
    }
    if (DrawSnowyButton(dev, g_pFont, "Close", (left + btnW + btnGap) * u, bottomY * u, btnW * u, btnH * u, mx, my, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0, click, u))
    {
        SettingsMenu::Close();
    }
    text(g_pSmallFont,"Auto-saved to .ini | /winter  /mods",left,bottomY+54,span,28,dim,DT_CENTER);
}

static void DrawDrawDistancePage(IDirect3DDevice9* dev, float width, float height, float mx, float my, bool down, bool click)
{
    using Tab = ModuriNav::ModuriTab;
    const float u = ModuriNav::Scale(width, height);
    const float W = width / u;
    const float rail = ModuriNav::RailWidth;
    const float end = (std::min)(740.f, W - 18.f);
    const float left = rail + 32.f, right = end - 32.f, span = right - left;
    constexpr DWORD red = 0xFFFF505E, ink = 0xFFF9F8FA, dim = 0xFFBEC0CA, line = 0x29FFFFFF;

    auto hit = [&](float x, float y, float w, float h) {
        return mx >= x * u && mx < (x + w) * u && my >= y * u && my < (y + h) * u;
    };
    auto box = [&](float x, float y, float w, float h, DWORD c) {
        DrawUtils::DrawFilledBox(dev, x * u, y * u, w * u, h * u, c);
    };
    auto text = [&](ID3DXFont* font, const char* str, float x, float y, float w, float h, DWORD col, DWORD align = DT_LEFT) {
        RECT r = { LONG(x * u), LONG(y * u), LONG((x + w) * u), LONG((y + h) * u) };
        if (!font || !str) return;
        ModuriNav::Text(font, nullptr, str, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOCLIP | align, col);
    };

    ModuriNav::Background(dev, end * u, u);
    if (ModuriNav::Sidebar(dev, g_pFont, g_pSmallFont, Tab::Count, mx, my, click, u, SettingsMenu::Close, false, 0.f, true))
        return;

    {
        const float closeW = 42.f;
        const bool closeHov = hit(end - closeW, 36.f, closeW, 50.f);
        DrawUtils::DrawIconCross(dev, (end - closeW * 0.5f) * u, 61.f * u, 6.0f * u, 1.8f * u, closeHov ? 0xFFFFFFFF : COL_MUTED);
        if (closeHov && click) { SettingsMenu::Close(); return; }
    }

    text(g_pTitleFont, "Draw distance", left, 36.f, span * 0.55f, 50.f, ink);
    text(g_pSmallFont, "LIVE PREVIEW", left + span * 0.50f, 36.f, span * 0.50f - 24.f, 50.f, dim, DT_RIGHT);
    text(g_pSmallFont, "Extend trees, palms and distant buildings without restarting.", left, 74.f, span, 30.f, dim);

    const ModuriNav::SettingsRows rows{ dev, g_pFont, g_pSmallFont, u, left, right, mx, my, click };
    ModuriNav::SettingsRows::scale = u;
    ModuriNav::SettingsRows::pageCaption = g_pSmallFont;

    const bool avail = IsDrawDistanceAvailable();
    int pct = avail ? GetDrawDistancePercent() : 0;

    // Live vector horizon preview (batched into 1 DrawPrimitiveUP call for minimal overhead)
    {
        const float px = left, py = 112.f, pw = span, ph = 132.f;
        const float t = static_cast<float>(pct) / 100.0f;

        struct TriVtx { float x, y, z, rhw; DWORD col; };
        TriVtx batch[512];
        int nVtx = 0;
        auto pushTri = [&](float x0, float y0, float x1, float y1, float x2, float y2, DWORD col) {
            if (nVtx + 3 > 512) return;
            batch[nVtx++] = { (px + x0) * u, (py + y0) * u, 0.f, 1.f, col };
            batch[nVtx++] = { (px + x1) * u, (py + y1) * u, 0.f, 1.f, col };
            batch[nVtx++] = { (px + x2) * u, (py + y2) * u, 0.f, 1.f, col };
        };
        auto pushRectV = [&](float rx, float ry, float rw, float rh, DWORD cTop, DWORD cBot) {
            if (nVtx + 6 > 512) return;
            const float x0 = (px + rx) * u, y0 = (py + ry) * u;
            const float x1 = (px + rx + rw) * u, y1 = (py + ry + rh) * u;
            batch[nVtx++] = { x0, y0, 0.f, 1.f, cTop };
            batch[nVtx++] = { x1, y0, 0.f, 1.f, cTop };
            batch[nVtx++] = { x0, y1, 0.f, 1.f, cBot };
            batch[nVtx++] = { x1, y0, 0.f, 1.f, cTop };
            batch[nVtx++] = { x1, y1, 0.f, 1.f, cBot };
            batch[nVtx++] = { x0, y1, 0.f, 1.f, cBot };
        };
        auto drawPine = [&](float cx, float baseY, float sz, DWORD col) {
            pushRectV(cx - sz * 0.08f, baseY - sz * 0.25f, sz * 0.16f, sz * 0.25f, col, col);
            pushTri(cx, baseY - sz * 1.00f, cx - sz * 0.30f, baseY - sz * 0.56f, cx + sz * 0.30f, baseY - sz * 0.56f, col);
            pushTri(cx, baseY - sz * 0.78f, cx - sz * 0.38f, baseY - sz * 0.34f, cx + sz * 0.38f, baseY - sz * 0.34f, col);
            pushTri(cx, baseY - sz * 0.54f, cx - sz * 0.45f, baseY - sz * 0.14f, cx + sz * 0.45f, baseY - sz * 0.14f, col);
        };
        auto lerpA = [](float vis, uint8_t maxA) -> DWORD {
            return static_cast<DWORD>((std::clamp)(vis, 0.f, 1.f) * static_cast<float>(maxA));
        };

        const float horY = ph * 0.68f;
        pushRectV(0.f, 0.f, pw, horY, 0xFF0E1424, 0xFF282B42);
        pushRectV(0.f, ph * 0.46f, pw, ph * 0.28f, 0x00FF505E, 0x26FF6B74);
        pushRectV(0.f, horY, pw, ph - horY, 0xFF141720, 0xFF0B0D14);

        const float farVis = (std::clamp)((t - 0.10f) / 0.65f, 0.f, 1.f);
        if (farVis > 0.02f)
        {
            const DWORD mtnCol = (lerpA(farVis, 215) << 24) | 0x2E354D;
            const DWORD capCol = (lerpA(farVis, 130) << 24) | 0x525D7D;
            pushTri(pw * 0.24f, horY - 52.f, pw * 0.04f, horY, pw * 0.44f, horY, mtnCol);
            pushTri(pw * 0.37f, horY - 38.f, pw * 0.20f, horY, pw * 0.56f, horY, mtnCol);
            pushTri(pw * 0.24f, horY - 52.f, pw * 0.19f, horY - 36.f, pw * 0.29f, horY - 36.f, capCol);

            const float skyVis = (std::clamp)((t - 0.25f) / 0.55f, 0.f, 1.f);
            if (skyVis > 0.02f)
            {
                const DWORD bldCol = (lerpA(skyVis, 200) << 24) | 0x283048;
                const float bldSpec[][3] = {
                    {0.62f, 14.f, 24.f}, {0.66f, 10.f, 36.f}, {0.70f, 16.f, 20.f},
                    {0.75f, 12.f, 42.f}, {0.80f, 15.f, 28.f}, {0.85f, 11.f, 32.f}, {0.90f, 14.f, 18.f}
                };
                for (const auto& b : bldSpec)
                    pushRectV(pw * b[0], horY - b[2], b[1], b[2], bldCol, bldCol);
            }
        }

        const float midFarVis = (std::clamp)((t - 0.03f) / 0.50f, 0.f, 1.f);
        if (midFarVis > 0.02f)
        {
            const DWORD hillCol = (lerpA(midFarVis, 230) << 24) | 0x1F2739;
            pushTri(pw * 0.58f, horY - 18.f, pw * 0.32f, horY + 4.f, pw * 0.92f, horY + 4.f, hillCol);
            pushTri(pw * 0.16f, horY - 14.f, 0.f, horY + 4.f, pw * 0.42f, horY + 4.f, hillCol);

            const float farTrees[][3] = {
                {0.10f, 16.f, 0.05f}, {0.16f, 19.f, 0.12f}, {0.23f, 17.f, 0.22f}, {0.31f, 21.f, 0.32f},
                {0.39f, 18.f, 0.45f}, {0.48f, 22.f, 0.30f}, {0.56f, 19.f, 0.20f}, {0.64f, 20.f, 0.52f},
                {0.73f, 18.f, 0.62f}, {0.82f, 21.f, 0.40f}, {0.91f, 17.f, 0.70f}
            };
            for (const auto& ft : farTrees)
            {
                const float tv = (std::clamp)((t - ft[2] * 0.75f) / 0.25f, 0.f, 1.f);
                if (tv > 0.03f)
                    drawPine(pw * ft[0], horY + 4.f, ft[1], (lerpA(tv, 235) << 24) | 0x223340);
            }
        }

        const float nearTrees[][3] = {
            {0.06f, 34.f, 0.00f}, {0.14f, 28.f, 0.00f}, {0.27f, 31.f, 0.05f},
            {0.44f, 27.f, 0.12f}, {0.79f, 33.f, 0.00f}, {0.89f, 38.f, 0.00f}, {0.95f, 29.f, 0.05f}
        };
        for (const auto& nt : nearTrees)
        {
            const float tv = (nt[2] <= 0.f) ? 1.f : (std::clamp)((t - nt[2] * 0.5f) / 0.20f, 0.f, 1.f);
            if (tv > 0.03f)
                drawPine(pw * nt[0], horY + 18.f, nt[1], (lerpA(tv, 250) << 24) | 0x16222C);
        }

        const uint8_t fogAlpha = static_cast<uint8_t>(185.f * (1.0f - t * 0.82f));
        const DWORD fogTop = (static_cast<DWORD>(fogAlpha / 3) << 24) | 0x1A2033;
        const DWORD fogMid = (static_cast<DWORD>(fogAlpha) << 24) | 0x242C42;
        pushRectV(0.f, horY - 40.f, pw, 42.f, fogTop, fogMid);
        pushRectV(0.f, horY + 2.f, pw, 22.f, fogMid, 0x00141720);

        pushTri(pw * 0.50f, horY + 6.f, pw * 0.42f, ph, pw * 0.58f, ph, 0xCC161922);
        pushTri(pw * 0.50f, horY + 10.f, pw * 0.494f, ph, pw * 0.506f, ph, 0x44FF505E);

        if (nVtx >= 3)
        {
            ModuriNav::detail::BeginFlat(dev);
            dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, nVtx / 3, batch, sizeof(TriVtx));
        }

        DrawUtils::DrawRoundedBorder(dev, px * u, py * u, pw * u, ph * u, 4.0f * u, 1.0f * u, 0x2EFFFFFF);
        const int treeMeters = (pct == 0) ? 300 : static_cast<int>(300.f + t * 450.f);
        const float horizonKm = 1.0f + (pct == 0 ? 0.0f : (t * 2.0f));
        char reachBuf[64];
        snprintf(reachBuf, sizeof(reachBuf), "~%dm trees  |  ~%.1f km horizon", treeMeters, horizonKm);
        text(g_pSmallFont, reachBuf, px + 12.f, py + ph - 26.f, pw - 24.f, 22.f, 0xDDE8ECF5, DT_RIGHT);
    }

    rows.section("VISIBILITY", 258.f);

    char valBuf[32];
    snprintf(valBuf, sizeof(valBuf), "%d%%", pct);

    const float prevPos = static_cast<float>(pct) / 100.0f;
    const float newPos = ModuriNav::SettingsRows::slider(
        dev, g_pFont, "Draw distance", valBuf,
        left * u, 302.f * u, span * u, 62.f * u,
        prevPos, mx, my, down && avail, click && avail, g_drawDistSliderActive, 1, 0);

    if (avail && fabsf(newPos - prevPos) > 0.001f)
    {
        int snapped = static_cast<int>(roundf(newPos * 20.0f)) * 5;
        snapped = (std::clamp)(snapped, 0, 100);
        if (snapped != pct)
        {
            SetDrawDistancePercent(snapped);
            pct = snapped;
        }
    }

    // Quick preset selector strip
    text(g_pSmallFont, "Quick presets", left, 378.f, span, 26.f, dim);
    const char* presetLabels[5] = { "Off", "Low", "Balanced", "High", "Ultra" };
    const int   presetVals[5]   = { 0, 10, 35, 65, 100 };
    const float slotW = span / 5.f;
    for (int i = 0; i < 5; ++i)
    {
        const float x = left + i * slotW;
        const bool selected = (pct == presetVals[i]);
        const bool over = avail && hit(x, 408.f, slotW, 40.f);
        text(g_pFont, presetLabels[i], x, 408.f, slotW, 38.f, selected ? ink : (over ? red : dim), DT_CENTER);
        box(x + 4.f, 446.f, slotW - 8.f, selected ? 3.f : 1.f, selected ? red : line);
        if (over && click && !selected)
        {
            if (SetDrawDistancePercent(presetVals[i]))
            {
                pct = presetVals[i];
                ShowToast("Saved");
            }
        }
    }

    // Dynamic FPS impact notice card
    const char* impactTitle = "FPS impact: None (GTA SA default)";
    const char* impactDesc  = "Original game view distance. Best option for maximum FPS.";
    DWORD impactCol = COL_GREEN;
    DWORD impactBg  = D3DCOLOR_ARGB(255, 14, 24, 18);
    DWORD impactBor = D3DCOLOR_ARGB(170, 34, 197, 94);
    if (pct > 0 && pct <= 20)
    {
        impactTitle = "FPS impact: Minimal (safe default)";
        impactDesc  = "Extends distant trees, palms and skyline with almost no FPS drop.";
        impactCol   = COL_GREEN;
        impactBg    = D3DCOLOR_ARGB(255, 14, 24, 18);
        impactBor   = D3DCOLOR_ARGB(170, 34, 197, 94);
    }
    else if (pct > 20 && pct <= 55)
    {
        impactTitle = "FPS impact: Moderate";
        impactDesc  = "Renders more distant trees and buildings. May lower FPS in dense cities.";
        impactCol   = COL_AMBER;
        impactBg    = D3DCOLOR_ARGB(255, 28, 22, 12);
        impactBor   = D3DCOLOR_ARGB(185, 245, 158, 11);
    }
    else if (pct > 55)
    {
        impactTitle = "FPS impact: High";
        impactDesc  = "Pushes trees and skyline far out. Lower this slider if your FPS drops.";
        impactCol   = COL_RED;
        impactBg    = D3DCOLOR_ARGB(255, 28, 14, 18);
        impactBor   = D3DCOLOR_ARGB(195, 239, 68, 68);
    }

    const float cardY = 472.f;
    const float cardH = 82.f;
    DrawUtils::DrawRoundedRect(dev, left * u, cardY * u, span * u, cardH * u, 4.0f * u, impactBg);
    DrawUtils::DrawRoundedBorder(dev, left * u, cardY * u, span * u, cardH * u, 4.0f * u, 1.0f * u, impactBor);
    DrawUtils::DrawRoundedRect(dev, (left + 14.f) * u, (cardY + 18.f) * u, 10.f * u, 10.f * u, 5.f * u, impactCol);
    if (g_pFont)
    {
        RECT rcIT = { LONG((left + 32.f) * u), LONG((cardY + 10.f) * u), LONG((right - 14.f) * u), LONG((cardY + 34.f) * u) };
        ModuriNav::Text(g_pFont, nullptr, impactTitle, -1, &rcIT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, impactCol);
    }
    if (g_pSmallFont)
    {
        RECT rcID = { LONG((left + 14.f) * u), LONG((cardY + 38.f) * u), LONG((right - 14.f) * u), LONG((cardY + cardH - 6.f) * u) };
        ModuriNav::Text(g_pSmallFont, nullptr, impactDesc, -1, &rcID, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
    }

    // Bottom 2-column action row
    const float bottomY = 578.f;
    const float btnGap = 14.f, btnW = (span - btnGap) * 0.5f, btnH = 50.f;
    if (DrawSnowyButton(dev, g_pFont, "Reset to Defaults", left * u, bottomY * u, btnW * u, btnH * u, mx, my, down, click, u))
    {
        if (avail) SetDrawDistancePercent(10);
        ShowToast("Reset!");
    }
    if (DrawSnowyButton(dev, g_pFont, "Close", (left + btnW + btnGap) * u, bottomY * u, btnW * u, btnH * u, mx, my, down, click, u))
    {
        SettingsMenu::Close();
    }
    text(g_pSmallFont, "Auto-saved to .ini | /dd  /mods", left, bottomY + 54.f, span, 28.f, dim, DT_CENTER);
}

// Other plugins draw independently. Restore chat when the last sidebar stops drawing.
extern "C" __declspec(dllexport) void __cdecl Moduri_MenuVisible()
{
    lastSidebarFrame = GetTickCount();
    otherSidebarVisible = true;
    if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
        g_suppressEscUntilTick = lastSidebarFrame + 350;
    SampUtils::SetMenuChatHidden(true);
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_ShouldSuppressEscPause()
{
    return g_isOpen || otherSidebarVisible || (GetTickCount() < g_suppressEscUntilTick);
}

void SettingsMenu::Render()
{
    Process();
    if (otherSidebarVisible && GetTickCount() - lastSidebarFrame > 100) {
        otherSidebarVisible = false;
        if (!g_isOpen) SampUtils::SetMenuChatHidden(false);
    }
    if (!g_isOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    if (pDevice)
        Render(pDevice);
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    if (!g_isOpen || !pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = ModuriNav::Scale(screenW,screenH);

    SampUtils::SetMenuChatHidden(true);
    EnsureFonts(pDevice, uiScale);

    if (g_pMenuSB && g_menuSbDev != pDevice)
    {
        g_pMenuSB->Release();
        g_pMenuSB = nullptr;
        if (g_pTextSprite) { g_pTextSprite->Release(); g_pTextSprite = nullptr; }
        g_menuSbDev = nullptr;
    }
    if (!g_pMenuSB)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &g_pMenuSB)) || !g_pMenuSB)
            return;
        g_menuSbDev = pDevice;
    }
    if (!g_pTextSprite || g_textSpriteDev != pDevice)
        Moduri_GetSharedTextSprite(pDevice);
    g_pMenuSB->Capture();
    ModuriNav::BeginDeferredText(g_pTextSprite);

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    auto cleanupAndExit = [&]() {
        ModuriNav::EndDeferredText();
        g_pMenuSB->Apply();
        pDevice->SetTransform(D3DTS_WORLD, &matWorld);
        pDevice->SetTransform(D3DTS_VIEW, &matView);
        pDevice->SetTransform(D3DTS_PROJECTION, &matProj);
        pDevice->SetViewport(&vp);
        DrawUtils::InvalidateRwCache();
    };

    D3DVIEWPORT9 screenVp = { 0, 0, static_cast<DWORD>(screenW), static_cast<DWORD>(screenH), 0.0f, 1.0f };
    pDevice->SetViewport(&screenVp);
    DrawUtils::Setup2DRenderState(pDevice);

    POINT pt = { 0, 0 };
    GetCursorPos(&pt);
    HWND hGameWnd = *reinterpret_cast<HWND*>(0x00C97C1C);
    if (!hGameWnd)
        hGameWnd = GetActiveWindow();
    if (hGameWnd)
        ScreenToClient(hGameWnd, &pt);

    RECT clientRect{};
    if (hGameWnd)
        GetClientRect(hGameWnd, &clientRect);
    const float clientW = static_cast<float>(clientRect.right - clientRect.left);
    const float clientH = static_cast<float>(clientRect.bottom - clientRect.top);
    const float mouseX = static_cast<float>(pt.x) * ((clientW > 0.0f) ? (screenW / clientW) : 1.0f);
    const float mouseY = static_cast<float>(pt.y) * ((clientH > 0.0f) ? (screenH / clientH) : 1.0f);

    const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    static bool s_lmbWasDown = true;
    const bool justOpened = (GetTickCount() - g_openTick < 250);
    const bool lmbClicked = lmbDown && !s_lmbWasDown && !justOpened;
    const bool lmbReleased = !lmbDown && s_lmbWasDown;
    s_lmbWasDown = lmbDown;

    auto finishMenu = [&](){
        // 5. Toast Notification (Bottom of Screen, Centered, Auto-Sized)
        // =========================================================================
        if (!g_toastText.empty() && (GetTickCount() - g_toastTick < 1000))
        {
            RECT rcCalc = { 0, 0, 0, 0 };
            if (g_pSmallFont)
                ModuriNav::Text(g_pSmallFont,nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

            const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
            const float minW  = 120.0f * uiScale;
            const float toastW = (std::max)(minW, textW + 36.0f * uiScale);
            const float toastH = 34.0f * uiScale;
            const float toastX = (screenW - toastW) * 0.5f;
            const float toastY = screenH - 60.0f * uiScale;

            DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_H);
            DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, g_winterView ? 0xFFFF626B : COL_PURPLE);

            RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
            if (g_pSmallFont)
                ModuriNav::Text(g_pSmallFont,nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
        }

        // Flush all batched menu text in 1 D3DXSprite pass before drawing the cursor on top!
        ModuriNav::FlushDeferredText();

        // Custom Vector Cursor on Top
        DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);

    };
    if(g_winterView){
        DrawWinterPage(pDevice,screenW,screenH,mouseX,mouseY,lmbClicked);
        if(!g_isOpen) SampUtils::SetMenuChatHidden(false);
        if(g_isOpen) finishMenu();
        cleanupAndExit();
        return;
    }
    if(g_drawDistView){
        DrawDrawDistancePage(pDevice,screenW,screenH,mouseX,mouseY,lmbDown,lmbClicked);
        if(!g_isOpen) SampUtils::SetMenuChatHidden(false);
        if(g_isOpen) finishMenu();
        cleanupAndExit();
        return;
    }

    struct ModRailEntry { ModuriNav::ModuriTab tab; const char* name; int icon; };
    const ModRailEntry allModEntries[12] = {
        { ModuriNav::ModuriTab::Hud,        "Card HUD",      0 },
        { ModuriNav::ModuriTab::Minimap,    "Minimap (3D)",  4 },
        { ModuriNav::ModuriTab::Speedo,     "Speedometer",   1 },
        { ModuriNav::ModuriTab::Map,        "Map (M)",       2 },
        { ModuriNav::ModuriTab::Overwatch,  "Overwatch",     3 },
        { ModuriNav::ModuriTab::Dialogs,    "Dialogs",       5 },
        { ModuriNav::ModuriTab::Grass,      "3D Grass",      6 },
        { ModuriNav::ModuriTab::Fixes,      "Police Lights", 7 },
        { ModuriNav::ModuriTab::Neon,       "Neon Lights",   9 },
        { ModuriNav::ModuriTab::Borderless, "Borderless",   10 },
        { ModuriNav::ModuriTab::ModManager, "Mod Commands",  8 },
        { ModuriNav::ModuriTab::LowFps,     "LOW FPS?",      1 }
    };
    const ModuriNav::ModuriTab activeTab = g_lowFpsView
        ? ModuriNav::ModuriTab::LowFps
        : (g_fixesView ? ModuriNav::ModuriTab::FixesAntiAfk : ModuriNav::ModuriTab::ModManager);
    std::vector<ModRailEntry> availMods;
    for (const auto& m : allModEntries)
    {
        if (ModuriNav::IsTabAvailable(m.tab, activeTab))
            availMods.push_back(m);
    }

    static int s_resizingEdge = 0;
    static float s_resizeStartMouseX = 0.0f, s_resizeStartWinX = 0.0f, s_resizeStartWinW = 0.0f;
    bool railCollapsed = ModuriNav::IsRailCollapsed();
    float colFactor = ModuriNav::GetColWidthFactor();
    const float padX = 14.0f * uiScale;
    const float splitGap = 14.0f * uiScale;
    const float colGap = 12.0f * uiScale;
    const float baseColW = 314.0f;
    float railW = ModuriNav::RailWidth * uiScale;
    float colW = baseColW * colFactor * uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 42.0f * uiScale;
    const float gap = 8.0f * uiScale;
    const float titleH = 48.0f * uiScale;

    const int maxRows = ModuriNav::GetCompactRailRows(activeTab, g_fixesView ? 13 : g_lowFpsView ? 7 : 13);
    const float winH = titleH + 30.0f * uiScale + static_cast<float>(maxRows + 1) * (btnH + gap) + 28.0f * uiScale;

    if (g_winPosX < 0.0f || g_winPosY < 0.0f || g_winPosX > screenW - 80.0f || g_winPosY > screenH - 80.0f)
    {
        g_winPosX = (screenW - winW) * 0.5f;
        g_winPosY = (screenH - winH) * 0.5f;
    }

    bool resizeHover = false;
    ModuriNav::UpdateWindowResize(
        mouseX, mouseY, lmbClicked, lmbDown, lmbReleased, false,
        padX, splitGap, colGap, baseColW, titleH, uiScale,
        g_winPosX, g_winPosY, winW, winH,
        railCollapsed, colFactor,
        s_resizingEdge, s_resizeStartMouseX, s_resizeStartWinX, s_resizeStartWinW,
        resizeHover);
    if (s_resizingEdge != 0)
    {
        railW = ModuriNav::RailWidth * uiScale;
        colW = baseColW * colFactor * uiScale;
        rightAreaOffX = padX + railW + splitGap * 2.0f;
        rightAreaW = colW * 2.0f + colGap;
        winW = rightAreaOffX + rightAreaW + padX;
    }

    const float closeAreaW = 42.0f * uiScale;
    const bool inTitleBar = (mouseX >= g_winPosX && mouseX <= g_winPosX + winW - closeAreaW &&
                             mouseY >= g_winPosY && mouseY <= g_winPosY + titleH);

    if (lmbClicked && inTitleBar && s_resizingEdge == 0)
    {
        g_dragging = false;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased) g_dragging = false;
    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = 0.f;
    g_winPosY = (std::max)(0.f,(std::min)(38.f*uiScale,screenH-winH));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const bool uiClicked = lmbClicked && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !g_dragging && (s_resizingEdge == 0);

    // Window shadow & Dark OLED background (no full-screen dimming)
    ModuriNav::Background(pDevice,winW,uiScale);



    // Header Title
    RECT rcTitle = {
        static_cast<LONG>(winX + 326.0f * uiScale),
        static_cast<LONG>(winY),
        static_cast<LONG>(winX + winW - closeAreaW),
        static_cast<LONG>(winY + titleH)
    };
    if (g_pTitleFont)
    {
        const char* hdrTitle = g_lowFpsView
            ? "Low FPS? - Performance Helper"
            : (g_winterView
                ? "Season Switcher - Summer / Winter"
                : (g_fixesView ? "Settings - Fixes & Anti-AFK" : "Settings - Mod Commands"));
        const DWORD hdrCol = g_lowFpsView ? COL_RED : (g_winterView ? (g_winterActive ? COL_ICE : COL_AMBER) : COL_TEXT);
        ModuriNav::Text(g_pTitleFont,nullptr, hdrTitle, -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hdrCol);
    }

    // Close (X) button
    const float closeAreaX = winX + winW - closeAreaW;
    const bool closeHover = (mouseX >= closeAreaX && mouseX <= winX + winW && mouseY >= winY && mouseY <= winY + titleH);
    DrawUtils::DrawIconCross(pDevice, closeAreaX + closeAreaW * 0.5f, winY + titleH * 0.5f, 6.0f * uiScale, 1.8f * uiScale, closeHover ? 0xFFFFFFFF : COL_MUTED);
    if (closeHover && uiClicked)
    {
        Close();
        cleanupAndExit();
        return;
    }

    // Dividers

    const float sepX = winX + padX + railW + splitGap;
    DrawUtils::DrawFilledBox(pDevice, sepX, winY + titleH + 1.0f, 1.0f, winH - titleH - 2.0f, COL_BORDER);

    const float secLabelY = winY + titleH + 8.0f * uiScale;
    const float rowsTopY  = secLabelY + 22.0f * uiScale;
    const float rx        = winX + padX;
    const float rightX    = winX + rightAreaOffX;
    const float col1X     = rightX;
    const float col2X     = rightX + colW + colGap;

    bool railToggled = false;
    bool railBtnHovered = false;
    ModuriNav::DrawRailHeader(pDevice, g_pSmallFont, rx, secLabelY, railW, railCollapsed, mouseX, mouseY, uiClicked, uiScale, railToggled, railBtnHovered);

    if (g_pSmallFont)
    {
        RECT rcCol1Cap = { static_cast<LONG>(col1X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col1X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
        RECT rcCol2Cap = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(secLabelY), static_cast<LONG>(col2X + colW), static_cast<LONG>(secLabelY + 18.0f * uiScale) };
        if (g_lowFpsView)
        {
            ModuriNav::Text(g_pSmallFont,nullptr, "PERFORMANCE BOOST", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_RED);
        }
        else if (!g_fixesView)
        {
            ModuriNav::Text(g_pSmallFont,nullptr, "HOTKEYS", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }
    }

    const char* hoveredRailTip = (!g_dragging && s_resizingEdge == 0 && railBtnHovered)
        ? (railCollapsed ? "Reopen Mods Menu" : "Collapse to Icons")
        : nullptr;
    float hoveredRailTipCy = secLabelY + 9.0f * uiScale;

    // =========================================================================
    // 1. Left Permanent Mods Navigation Rail (with collapsible More settings)
    // =========================================================================
    if (ModuriNav::DrawLeftRail(
            pDevice, g_pFont, g_pSmallFont, activeTab,
            rx, rowsTopY, railW, btnH, gap, maxRows, railCollapsed,
            mouseX, mouseY, uiDown, uiClicked, uiScale,
            DrawModIconByType, SettingsMenu::Close, g_winPosX, g_winPosY,
            hoveredRailTip, hoveredRailTipCy))
    {
        cleanupAndExit();
        return;
    }

    // =========================================================================
    // 2. Main Right Content Area: either LOW FPS? view OR Mod Commands view
    // =========================================================================
    const float actionY = rowsTopY + static_cast<float>(maxRows) * (btnH + gap);

    if (g_lowFpsView)
    {
        const bool hasPs = IsProperShadersIniAvailable();
        const bool hasGrass = IsGrassModAvailable();
        const bool hasDd = IsDrawDistanceAvailable();
        const bool psEnabled = hasPs && IsProperShadersEnabled();
        const bool grassEnabled = hasGrass && IsGrassModEnabled();
        const int  ddPercent = hasDd ? GetDrawDistancePercent() : 0;
        const bool ddEnabled = hasDd && (ddPercent > 0);

        // Top status banner across full right area
        const bool isLowFps = (g_currentFps > 0 && g_currentFps < 50);
        const float bannerH = 86.0f * uiScale;
        const DWORD banBg  = isLowFps ? D3DCOLOR_ARGB(255, 24, 12, 16) : D3DCOLOR_ARGB(255, 16, 17, 26);
        const DWORD banBor = isLowFps ? D3DCOLOR_ARGB(195, 239, 68, 68) : D3DCOLOR_ARGB(180, 255, 80, 94);
        const DWORD dotCol = isLowFps ? COL_RED : COL_GREEN;
        DrawUtils::DrawRoundedRect(pDevice, rightX, rowsTopY, rightAreaW, bannerH, 4.0f * uiScale, banBg);
        DrawUtils::DrawRoundedBorder(pDevice, rightX, rowsTopY, rightAreaW, bannerH, 4.0f * uiScale, 1.0f * uiScale, banBor);

        DrawUtils::DrawRoundedRect(pDevice, rightX + 14.0f * uiScale, rowsTopY + 18.0f * uiScale,
                                   10.0f * uiScale, 10.0f * uiScale, 5.0f * uiScale, dotCol);

        char fpsHdr[96];
        if (isLowFps)
            sprintf_s(fpsHdr, "Low FPS detected (%d FPS) - Boost your performance", g_currentFps);
        else if (g_currentFps > 0)
            sprintf_s(fpsHdr, "Performance & FPS (%d FPS) - Manage heavy mods", g_currentFps);
        else
            sprintf_s(fpsHdr, "Performance & FPS - Manage heavy mods");

        if (g_pFont)
        {
            RECT rcH = { static_cast<LONG>(rightX + 32.0f * uiScale), static_cast<LONG>(rowsTopY + 10.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(rowsTopY + 34.0f * uiScale) };
            ModuriNav::Text(g_pFont,nullptr, fpsHdr, -1, &rcH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, isLowFps ? COL_RED : COL_TEXT);
        }
        if (g_pSmallFont)
        {
            RECT rcB = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(rowsTopY + 38.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(rowsTopY + bannerH - 8.0f * uiScale) };
            ModuriNav::Text(g_pSmallFont,nullptr, "Disable heavy graphics mods below for higher FPS. Re-enable anytime in Mod Commands -> Performance / FPS.", -1, &rcB, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
        }

        // Toggle rows (ONLY for mods actually installed!)
        float curY = rowsTopY + bannerH + 14.0f * uiScale;
        const float rowH = 58.0f * uiScale;

        auto drawPerfToggleRow = [&](const char* title, const char* desc, bool enabled, bool pendingRestart) -> bool {
            const ModuriNav::SettingsRows rows{pDevice,g_pFont,g_pSmallFont,uiScale,rightX/uiScale,
                (rightX+rightAreaW)/uiScale,mouseX,mouseY,uiClicked};
            const bool changed=rows.toggle(curY/uiScale,title,desc,enabled,true,rowH/uiScale);
            if(pendingRestart) DrawUtils::DrawFilledBox(pDevice,rightX-9*uiScale,curY,3*uiScale,rowH,COL_AMBER);
            curY += rowH + 10.f*uiScale;
            return changed;
        };

        if (hasPs)
        {
            const bool psPending = g_psInitialCaptured && (psEnabled != g_psInitialEnabled);
            const char* psDesc = psPending
                ? "Saved to ProperShaders - Base.ini - restart GTA SA to apply."
                : "High FPS cost. Restart required.";
            if (drawPerfToggleRow("Proper Shaders", psDesc, psEnabled, psPending))
            {
                const bool newVal = !psEnabled;
                if (SetProperShadersEnabled(newVal))
                {
                    const bool pending = g_psInitialCaptured && (newVal != g_psInitialEnabled);
                    ShowToast(pending ? "Saved - Restart game" : "Saved");
                }
                else
                {
                    ShowToast("Save failed");
                }
            }
        }

        if (hasGrass)
        {
            const char* grassDesc = "High FPS cost. Applies live.";
            if (drawPerfToggleRow("3D Grass", grassDesc, grassEnabled, false))
            {
                if (SetGrassModEnabled(!grassEnabled))
                    ShowToast(!grassEnabled ? "3D Grass enabled" : "3D Grass disabled");
                else
                    ShowToast("Save failed");
            }
        }

        if (hasDd)
        {
            const char* ddDesc = "Applies live. Lowering this increases FPS in open areas.";
            if (drawPerfToggleRow("Draw distance", ddDesc, ddEnabled, false))
            {
                const int nextPct = ddEnabled ? 0 : 10;
                if (SetDrawDistancePercent(nextPct))
                    ShowToast(nextPct > 0 ? "Draw distance enabled" : "Draw distance disabled");
                else
                    ShowToast("Save failed");
            }
        }

        if (!hasPs && !hasGrass && !hasDd)
        {
            DrawUtils::DrawRoundedRect(pDevice, rightX, curY, rightAreaW, rowH, 4.0f * uiScale, COL_PANEL);
            DrawUtils::DrawRoundedBorder(pDevice, rightX, curY, rightAreaW, rowH, 4.0f * uiScale, 1.0f * uiScale, COL_BORDER);
            if (g_pSmallFont)
            {
                RECT rcNone = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(curY), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(curY + rowH) };
                ModuriNav::Text(g_pSmallFont,nullptr, "No heavy graphics mods (Proper Shaders / 3D Grass / Draw distance) detected.", -1, &rcNone, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }
            curY += rowH + 10.0f * uiScale;
        }

        // Clear modern-game amber notice whenever Proper Shaders was toggled
        const bool psRestartNeeded = hasPs && g_psInitialCaptured && (IsProperShadersEnabled() != g_psInitialEnabled);
        if (psRestartNeeded)
        {
            const float noticeH = 66.0f * uiScale;
            const DWORD ambBg  = D3DCOLOR_ARGB(255, 28, 22, 12);
            const DWORD ambBor = D3DCOLOR_ARGB(195, 245, 158, 11);
            DrawUtils::DrawRoundedRect(pDevice, rightX, curY + 4.0f * uiScale, rightAreaW, noticeH, 4.0f * uiScale, ambBg);
            DrawUtils::DrawRoundedBorder(pDevice, rightX, curY + 4.0f * uiScale, rightAreaW, noticeH, 4.0f * uiScale, 1.0f * uiScale, ambBor);

            DrawUtils::DrawRoundedRect(pDevice, rightX + 14.0f * uiScale, curY + 19.0f * uiScale,
                                       10.0f * uiScale, 10.0f * uiScale, 5.0f * uiScale, COL_AMBER);

            if (g_pFont)
            {
                RECT rcRH = { static_cast<LONG>(rightX + 32.0f * uiScale), static_cast<LONG>(curY + 11.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(curY + 35.0f * uiScale) };
                ModuriNav::Text(g_pFont,nullptr, "Game Restart Required", -1, &rcRH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_AMBER);
            }
            if (g_pSmallFont)
            {
                RECT rcRB = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(curY + 38.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(curY + noticeH) };
                ModuriNav::Text(g_pSmallFont,nullptr, "Your Proper Shaders change has been saved. Please restart GTA SA / SA-MP for it to take effect.", -1, &rcRB, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
            }
        }

        // Bottom Action Row for Low FPS view
        if (DrawSnowyButton(pDevice, g_pFont, "Re-enable All", col1X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            bool changedRestart = false;
            if (hasPs)
            {
                SetProperShadersEnabled(true);
                if (g_psInitialCaptured && !g_psInitialEnabled)
                    changedRestart = true;
            }
            if (hasGrass)
                SetGrassModEnabled(true);
            if (hasDd)
                SetDrawDistancePercent(10);
            ShowToast(changedRestart ? "Reset - Restart game" : "Reset!");
        }

        if (DrawSnowyButton(pDevice, g_pFont, "Close", col2X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }
    }
    else if (g_fixesView)
    {
        const std::string fakeEscIni = FindModIniPath("FakeESC\\FakeESC.ini", "FakeESC.ini");
        const std::string sampFixIni = FindModIniPath("SampFixes\\SampFixes.ini", "SampFixes.ini");

        const ModuriNav::SettingsRows rows{pDevice,g_pFont,g_pSmallFont,uiScale,
            rightX/uiScale,(rightX+rightAreaW)/uiScale,mouseX,mouseY,uiClicked};
        float y = secLabelY/uiScale;
        rows.section("FAKE ESC & ANTI-AFK",y);
        y += 42;
        const bool hasFake = !fakeEscIni.empty();
        const bool antiAfk = ReadIniBool(fakeEscIni, "FakeESC", "AntiAfk", true);
        if (rows.toggle(y, "Anti-AFK (Background)", "Run game in background. Restart required.", antiAfk, hasFake))
        {
            WriteIniBool(fakeEscIni, "FakeESC", "AntiAfk", !antiAfk);
            SyncSampfuncsAntipause(!antiAfk);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        y += rows.Height;

        const bool transEsc = ReadIniBool(fakeEscIni, "FakeESC", "TransparentEsc", true);
        if (rows.toggle(y, "Transparent ESC Menu", "Live world behind ESC. Restart required.", transEsc, hasFake))
        {
            WriteIniBool(fakeEscIni, "FakeESC", "TransparentEsc", !transEsc);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        y += rows.Height;

        const bool muteInactive = ReadIniBool(fakeEscIni, "FakeESC", "MuteAudioWhenInactive", true);
        if (rows.toggle(y, "Mute When Inactive", "Mute audio when tabbed out. Restart required.", muteInactive, hasFake))
        {
            WriteIniBool(fakeEscIni, "FakeESC", "MuteAudioWhenInactive", !muteInactive);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        y += rows.Height;

        // Live toggle for KillFeed.asi (applies immediately without restart!)
        HMODULE hKf = GetModuleHandleA("KillFeed.asi");
        if (!hKf) hKf = GetModuleHandleA("KillFeed");
        const std::string kfIni = FindModIniPath("KillFeed\\KillFeed.ini", "KillFeed.ini");
        const bool hasKf = (hKf != nullptr || !kfIni.empty());
        bool kfEnabled = ReadIniBool(kfIni, "Settings", "Enabled", true);
        if (hKf)
        {
            using IsKfFn = bool(*)();
            if (auto fn = reinterpret_cast<IsKfFn>(GetProcAddress(hKf, "Moduri_IsKillFeedEnabled")))
                kfEnabled = fn();
        }
        if (rows.toggle(y, "Modern Kill Feed", "Show eliminations in the updated feed.", kfEnabled, hasKf))
        {
            const bool nextVal = !kfEnabled;
            if (hKf)
            {
                using SetKfFn = void(*)(bool);
                if (auto fn = reinterpret_cast<SetKfFn>(GetProcAddress(hKf, "Moduri_SetKillFeedEnabled")))
                    fn(nextVal);
            }
            WriteIniBool(kfIni, "Settings", "Enabled", nextVal);
            ShowToast("Saved");
        }
        y += rows.Height;

        y += 20;
        rows.section("SAMP FIXES",y);
        y += 42;
        const bool hasSf = !sampFixIni.empty();
        const bool weapBack = ReadIniBool(sampFixIni, "VisualFix", "WeaponsOnBack", true);
        if (rows.toggle(y, "Weapons on Back", "Show carried items on the character. Restart required.", weapBack, hasSf))
        {
            WriteIniBool(sampFixIni, "VisualFix", "WeaponsOnBack", !weapBack);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        y += rows.Height;

        const bool radioOff = ReadIniBool(sampFixIni, "AudioFix", "DefaultRadioOff", true);
        if (rows.toggle(y, "Auto Radio Off", "Start with the vehicle radio off. Restart required.", radioOff, hasSf))
        {
            WriteIniBool(sampFixIni, "AudioFix", "DefaultRadioOff", !radioOff);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        y += rows.Height;

        HMODULE hSf = GetModuleHandleA("SampFixes.asi");
        if (!hSf) hSf = GetModuleHandleA("SampFixes");

        bool infRun = ReadIniBool(sampFixIni, "GameplayFix", "InfiniteRun", true);
        if (hSf)
        {
            using IsInfRunFn = bool(*)();
            if (auto fn = reinterpret_cast<IsInfRunFn>(GetProcAddress(hSf, "Moduri_IsInfiniteRunEnabled")))
                infRun = fn();
        }
        if (rows.toggle(y, "Infinite Run", "Sprint without running out of stamina.", infRun, (hSf != nullptr || hasSf)))
        {
            const bool nextVal = !infRun;
            if (hSf)
            {
                using SetInfRunFn = void(*)(bool);
                if (auto fn = reinterpret_cast<SetInfRunFn>(GetProcAddress(hSf, "Moduri_SetInfiniteRunEnabled")))
                    fn(nextVal);
            }
            WriteIniBool(sampFixIni, "GameplayFix", "InfiniteRun", nextVal);
            ShowToast("Saved");
        }
        y += rows.Height;

        const bool carFps = ReadIniBool(sampFixIni, "VisualFix", "CarSpeedFpsFix", true);
        if (rows.toggle(y, "Car Speed FPS Fix", "Fix car speed at high FPS. Restart required.", carFps, hasSf))
        {
            WriteIniBool(sampFixIni, "VisualFix", "CarSpeedFpsFix", !carFps);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        y += rows.Height;

        bool unlock100 = ReadIniBool(sampFixIni, "VisualFix", "UnlockFpsLimit", true);
        if (hSf)
        {
            using IsUnlockFn = bool(*)();
            if (auto fn = reinterpret_cast<IsUnlockFn>(GetProcAddress(hSf, "Moduri_IsUnlockFpsLimitEnabled")))
                unlock100 = fn();
        }
        if (rows.toggle(y, "Unlock 100+ FPS", "Allow frame rates above 100 FPS.", unlock100, (hSf != nullptr || hasSf)))
        {
            const bool nextVal = !unlock100;
            if (hSf)
            {
                using SetUnlockFn = void(*)(bool);
                if (auto fn = reinterpret_cast<SetUnlockFn>(GetProcAddress(hSf, "Moduri_SetUnlockFpsLimitEnabled")))
                    fn(nextVal);
            }
            WriteIniBool(sampFixIni, "VisualFix", "UnlockFpsLimit", nextVal);
            ShowToast("Saved");
        }
        y += rows.Height;

        // Amber Restart Notice Banner (same clean style as LOW FPS? view)
        if (g_fixesRestartDirty)
            rows.label(g_pFont,"Game Restart Required",rows.left,y+20,rows.right-rows.left,38,COL_AMBER);
    }
    else
    {
        // =====================================================================
        // Stacked full-width layout: Hotkeys -> Chat Commands -> Open Mod Settings
        // =====================================================================
        constexpr DWORD COL_LINE_SUB = D3DCOLOR_ARGB(255, 30, 30, 40);
        constexpr DWORD COL_ROW_HOV  = D3DCOLOR_ARGB(255, 16, 16, 26);
        constexpr DWORD COL_CMD_TXT  = ModuriNav::Accent;
        constexpr DWORD COL_KEY_BG   = D3DCOLOR_ARGB(255, 24, 25, 36);
        constexpr DWORD COL_KEY_BOR  = D3DCOLOR_ARGB(255, 48, 50, 68);

        const float rowH1 = 46.0f * uiScale;
        const float cmdColW = 112.0f * uiScale;
        float c1y = rowsTopY;

        auto drawKeycap = [&](float kx, float ky, const char* label) -> float {
            ID3DXFont* kFont = g_pFont ? g_pFont : g_pSmallFont;
            float kw = 26.0f * uiScale;
            if (kFont)
            {
                RECT rcCalc = {0, 0, 0, 0};
                ModuriNav::Text(kFont,nullptr, label, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
                kw = (std::max)(26.0f * uiScale, static_cast<float>(rcCalc.right - rcCalc.left) + 14.0f * uiScale);
            }
            const float kh = 24.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, kx, ky, kw, kh, 3.0f * uiScale, COL_KEY_BG);
            DrawUtils::DrawRoundedBorder(pDevice, kx, ky, kw, kh, 3.0f * uiScale, 1.0f * uiScale, COL_KEY_BOR);
            if (kFont)
            {
                RECT rcK = { static_cast<LONG>(kx), static_cast<LONG>(ky), static_cast<LONG>(kx + kw), static_cast<LONG>(ky + kh) };
                ModuriNav::Text(kFont,nullptr, label, -1, &rcK, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
            return kw;
        };

        struct HotkeyEntry { const char* k1; const char* k2; const char* title; const char* sub; };
        std::vector<HotkeyEntry> hotkeys;
        hotkeys.push_back({ "/mods", nullptr, "Mod settings menu",   "Open mod settings & commands" });
        char cruiseKey[64] = "=";
        if (auto plugin = GetModuleHandleA("CruiseControl.asi")) {
            auto key = reinterpret_cast<int(__cdecl*)()>(GetProcAddress(plugin, "Cruise_Key"));
            if (key) GetKeyNameTextA(MapVirtualKeyA(key(), MAPVK_VK_TO_VSC) << 16, cruiseKey, 64);
            hotkeys.push_back({ cruiseKey, nullptr, "Cruise control", "Set mode & key in /cruisemod" });
            hotkeys.push_back({ "/run", nullptr, "Auto run", "On foot for up to 30 seconds" });
        } else {
            hotkeys.push_back({ "=", nullptr, "Cruise control", "Hold current vehicle speed" });
        }
        hotkeys.push_back({ "M",   nullptr, "Fullscreen map",        "GPS waypoint, zones & radar view" });
        if (ModuriNav::IsTabAvailable(ModuriNav::ModuriTab::Borderless, activeTab))
            hotkeys.push_back({ "Alt", "Enter", "Borderless / Windowed", "Instant switch without restarting" });

        for (size_t i = 0; i < hotkeys.size(); ++i)
        {
            const auto& h = hotkeys[i];

            if (i > 0)
                DrawUtils::DrawFilledBox(pDevice, rightX + 4.0f * uiScale, c1y, rightAreaW - 8.0f * uiScale, 1.0f, COL_LINE_SUB);

            const float ky = c1y + (rowH1 - 24.0f * uiScale) * 0.5f;
            float kx = rightX + 6.0f * uiScale;
            float w1 = drawKeycap(kx, ky, h.k1);
            if (h.k2)
                drawKeycap(kx + w1 + 4.0f * uiScale, ky, h.k2);

            ID3DXFont* titleFont = g_pFont ? g_pFont : g_pSmallFont;
            if (titleFont)
            {
                const float tx = rightX + cmdColW;
                const float tw = (std::max)(40.0f * uiScale, rightX + rightAreaW - tx - 8.0f * uiScale);
                std::string fitTitle = TruncateTextToWidth(titleFont, h.title, tw);
                RECT rcT = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 3.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 23.0f * uiScale) };
                ModuriNav::Text(titleFont,nullptr, fitTitle.c_str(), -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

                if (g_pSmallFont)
                {
                    std::string fitSub = TruncateTextToWidth(g_pSmallFont, h.sub, tw);
                    RECT rcS = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 24.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 44.0f * uiScale) };
                    ModuriNav::Text(g_pSmallFont,nullptr, fitSub.c_str(), -1, &rcS, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }
            }


            c1y += rowH1;
        }

        // Sub-caption: CHAT COMMANDS
        c1y += 10.0f * uiScale;
        if (g_pSmallFont)
        {
            RECT rcSubCap = { static_cast<LONG>(rightX + 4.0f * uiScale), static_cast<LONG>(c1y), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(c1y + 18.0f * uiScale) };
            ModuriNav::Text(g_pSmallFont,nullptr, "CHAT COMMANDS", -1, &rcSubCap, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }
        c1y += 20.0f * uiScale;

        struct ChatCmdEntry { const char* cmd; const char* arg; const char* title; const char* sub; bool openSnow; };
        const ChatCmdEntry chatCmds[] = {
            { "/snow",  "",      "Season switcher",  "Winter roads, snow & grass", true },
            { "/sett",  " 0-23", "Set game time",    "Auto-applies on rejoin",     false },
            { "/setw",  " 0-45", "Set game weather", "Auto-applies on rejoin",     false },
            { "/recon", "",      "Fast reconnect",   "Instant reconnect to server",false }
        };
        for (int i = 0; i < 4; ++i)
        {
            const auto& c = chatCmds[i];
            const bool hov = (mouseX >= rightX && mouseX <= rightX + rightAreaW && mouseY >= c1y && mouseY < c1y + rowH1);
            if (hov)
                DrawUtils::DrawRoundedRect(pDevice, rightX, c1y + 1.0f, rightAreaW, rowH1 - 2.0f, 4.0f * uiScale, COL_ROW_HOV);
            else if (i > 0)
                DrawUtils::DrawFilledBox(pDevice, rightX + 4.0f * uiScale, c1y, rightAreaW - 8.0f * uiScale, 1.0f, COL_LINE_SUB);

            ID3DXFont* titleFont = g_pFont ? g_pFont : g_pSmallFont;
            if (titleFont)
            {
                // Draw command in soft purple + optional muted arg (no heavy box)
                RECT rcCmd = { static_cast<LONG>(rightX + 6.0f * uiScale), static_cast<LONG>(c1y), static_cast<LONG>(rightX + cmdColW - 4.0f * uiScale), static_cast<LONG>(c1y + rowH1) };
                ModuriNav::Text(titleFont,nullptr, c.cmd, -1, &rcCmd, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, c.openSnow ? COL_ICE : COL_CMD_TXT);

                if (c.arg[0] && g_pSmallFont)
                {
                    RECT rcMeasure = {0, 0, 0, 0};
                    ModuriNav::Text(titleFont,nullptr, c.cmd, -1, &rcMeasure, DT_CALCRECT | DT_SINGLELINE, 0);
                    float cmdW = static_cast<float>(rcMeasure.right - rcMeasure.left);
                    RECT rcArg = { static_cast<LONG>(rightX + 6.0f * uiScale + cmdW), static_cast<LONG>(c1y), static_cast<LONG>(rightX + cmdColW), static_cast<LONG>(c1y + rowH1) };
                    ModuriNav::Text(g_pSmallFont,nullptr, c.arg, -1, &rcArg, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }

                const float tx = rightX + cmdColW;
                const float tw = (std::max)(40.0f * uiScale, rightX + rightAreaW - tx - 8.0f * uiScale);
                std::string fitTitle = TruncateTextToWidth(titleFont, c.title, tw);
                RECT rcT = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 3.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 23.0f * uiScale) };
                ModuriNav::Text(titleFont,nullptr, fitTitle.c_str(), -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

                if (g_pSmallFont)
                {
                    std::string fitSub = TruncateTextToWidth(g_pSmallFont, c.sub, tw);
                    RECT rcS = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 24.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 44.0f * uiScale) };
                    ModuriNav::Text(g_pSmallFont,nullptr, fitSub.c_str(), -1, &rcS, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }
            }

            if (hov && uiClicked)
            {
                if (c.openSnow)
                {
                    g_winterView = true;
                    g_fixesView = false;
                    g_lowFpsView = false;
                }
                else
                {
                    CopyTextToClipboard(c.cmd);
                    ShowToast("Copied");
                }
            }
            c1y += rowH1;
        }

        // =====================================================================
        // Bottom section: Open Mod Settings (3-col grid across full rightAreaW)
        // =====================================================================
        c1y += 12.0f * uiScale;
        if (g_pSmallFont)
        {
            RECT rcModCap = { static_cast<LONG>(rightX + 4.0f * uiScale), static_cast<LONG>(c1y), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(c1y + 18.0f * uiScale) };
            ModuriNav::Text(g_pSmallFont,nullptr, "OPEN MOD SETTINGS", -1, &rcModCap, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }
        c1y += 20.0f * uiScale;

        struct ModShortcut { const char* cmd; const char* label; ModuriNav::ModuriTab tab; const char* dynId; };
        const ModShortcut shortcuts[] = {
            { "/hudmod",       "Card HUD",        ModuriNav::ModuriTab::Hud,            nullptr },
            { "/modminimap",   "Minimap (3D)",    ModuriNav::ModuriTab::Minimap,        nullptr },
            { "/modspeedo",     "Speedometer",     ModuriNav::ModuriTab::Speedo,         nullptr },
            { "/modmap",       "Map (M)",         ModuriNav::ModuriTab::Map,            nullptr },
            { "/modtab",       "Scoreboard",      ModuriNav::ModuriTab::ModManager,     "scoreboard" },
            { "/moddialogs",   "Dialogs",         ModuriNav::ModuriTab::Dialogs,        nullptr },
            { "/modgrass",     "3D Grass",        ModuriNav::ModuriTab::Grass,          nullptr },
            { "/policelights", "Police Lights",   ModuriNav::ModuriTab::Fixes,          nullptr },
            { "/modneon",      "Neon Lights",     ModuriNav::ModuriTab::Neon,           nullptr },
            { "/borderless",   "Borderless",      ModuriNav::ModuriTab::Borderless,     nullptr },
            { "/dmginf",       "Damage Informer", ModuriNav::ModuriTab::DamageInformer, nullptr },
            { "/autologin",    "AutoLogin",       ModuriNav::ModuriTab::ModManager,     "autologin" }
        };
        constexpr int numShortcuts = static_cast<int>(sizeof(shortcuts) / sizeof(shortcuts[0]));

        ModuriNav::DynamicModEntry dynMods[16];
        const int dynCount = ModuriNav::GetDynamicMods(dynMods, 16);
        auto findDyn = [&](const char* id) -> const ModuriNav::DynamicModEntry* {
            if (!id) return nullptr;
            for (int d = 0; d < dynCount; ++d)
            {
                if (dynMods[d].info && dynMods[d].info->id && _stricmp(dynMods[d].info->id, id) == 0)
                    return &dynMods[d];
            }
            return nullptr;
        };

        const float cellGap = 8.0f * uiScale;
        const float cellW = (rightAreaW - cellGap * 2.0f) / 3.0f;
        const float modRowH = 46.0f * uiScale;
        float c2y = c1y;

        for (int i = 0; i < numShortcuts; i += 3)
        {
            for (int col = 0; col < 3 && (i + col) < numShortcuts; ++col)
            {
                const auto& sc = shortcuts[i + col];
                const float cx = rightX + static_cast<float>(col) * (cellW + cellGap);
                const ModuriNav::DynamicModEntry* dynPtr = sc.dynId ? findDyn(sc.dynId) : nullptr;
                const bool avail = sc.dynId ? dynPtr != nullptr : ModuriNav::IsTabAvailable(sc.tab, activeTab);
                const bool hov = avail && (mouseX >= cx && mouseX <= cx + cellW && mouseY >= c2y && mouseY < c2y + modRowH);

                if (hov)
                    DrawUtils::DrawRoundedRect(pDevice, cx, c2y + 1.0f, cellW, modRowH - 2.0f, 4.0f * uiScale, COL_ROW_HOV);
                else if (i > 0)
                    DrawUtils::DrawFilledBox(pDevice, cx + 4.0f * uiScale, c2y, cellW - 8.0f * uiScale, 1.0f, COL_LINE_SUB);

                ID3DXFont* cmdFont = g_pFont ? g_pFont : g_pSmallFont;
                if (cmdFont)
                {
                    const float innerW = cellW - 10.0f * uiScale;
                    RECT rcCmd = { static_cast<LONG>(cx + 5.0f * uiScale), static_cast<LONG>(c2y + 2.0f * uiScale), static_cast<LONG>(cx + cellW - 5.0f * uiScale), static_cast<LONG>(c2y + 22.0f * uiScale) };
                    ModuriNav::Text(cmdFont,nullptr, sc.cmd, -1, &rcCmd, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, avail ? COL_CMD_TXT : COL_MUTED);

                    if (g_pSmallFont)
                    {
                        std::string fitLbl = TruncateTextToWidth(g_pSmallFont, sc.label, innerW);
                        RECT rcLbl = { static_cast<LONG>(cx + 5.0f * uiScale), static_cast<LONG>(c2y + 22.0f * uiScale), static_cast<LONG>(cx + cellW - 5.0f * uiScale), static_cast<LONG>(c2y + modRowH - 1.0f) };
                        ModuriNav::Text(g_pSmallFont,nullptr, fitLbl.c_str(), -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, avail ? COL_TEXT2 : D3DCOLOR_ARGB(140, 154, 154, 176));
                    }
                }

                if (hov && uiClicked)
                {
                    bool switched = dynPtr
                        ? ModuriNav::SwitchToDynamic(dynPtr, SettingsMenu::Close, g_winPosX, g_winPosY)
                        : ModuriNav::SwitchTo(sc.tab, activeTab, SettingsMenu::Close, g_winPosX, g_winPosY);
                    if (switched)
                    {
                        cleanupAndExit();
                        return;
                    }
                }
            }
            c2y += modRowH;
        }

        // Bottom Action Row for Commands view: 3 equal buttons across full rightAreaW
        const float cmdsActionY = (std::max)(actionY, c2y + 8.0f * uiScale);
        const float btnGap3 = 10.0f * uiScale;
        const float thirdW = (rightAreaW - 2.0f * btnGap3) / 3.0f;
        if (DrawSnowyButton(pDevice, g_pSmallFont ? g_pSmallFont : g_pFont, "Fixes & Anti-AFK", rightX, cmdsActionY, thirdW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_fixesView = true;
            g_lowFpsView = false;
        }
        if (DrawSnowyButton(pDevice, g_pSmallFont ? g_pSmallFont : g_pFont, "Performance / FPS", rightX + thirdW + btnGap3, cmdsActionY, thirdW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_lowFpsView = true;
            g_fixesView = false;
            g_fpsOnOpen = g_currentFps;
        }

        if (DrawSnowyButton(pDevice, g_pFont, "Close", rightX + 2.0f * (thirdW + btnGap3), cmdsActionY, thirdW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }
    }

    const float footY = winY + winH - 28.0f * uiScale;
    RECT rcFoot = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * uiScale) };
    if (g_pSmallFont && !g_fixesView)
    {
        const char* footTxt = g_winterView
            ? "Applies live via Proper Shaders (no restart) | /snow  /mods"
            : "/sett, /setw and /recon copy to clipboard. /snow and mod links open settings.";
        ModuriNav::Text(g_pSmallFont,nullptr, footTxt, -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
    }

    ModuriNav::DrawResizeGripAndTooltip(pDevice, g_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);

    // =========================================================================
    finishMenu();
    cleanupAndExit();
}
