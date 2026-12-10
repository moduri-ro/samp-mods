#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include "SettingsMenu.h"
#include "DrawUtils.h"
#include "MenuIcons.h"
#include "ModLoaderConfig.h"
#include "ModuriNav.h"
#include "SampUtils.h"
#include "SeasonArt.h"
#include "../../tools/shared/EmbeddedInterFont.h"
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
    constexpr DWORD COL_PURPLE    = D3DCOLOR_ARGB(255, 139, 92, 246);  // #8B5CF6 Purple accent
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
    bool g_fixesRestartDirty = false;
    bool g_psInitialCaptured = false;
    bool g_psInitialEnabled = true;

    // Live Season Switcher state (synced with Proper Shaders 12-26 INIs + ModManager.ini)
    bool g_seasonStateSynced = false;
    bool g_psSnowSupported = false;
    bool g_winterActive = false;
    bool g_snowfallEnabled = false;
    bool g_roofShelterEnabled = true;
    bool g_parkedCarsSnow = true;
    bool g_autoDisableGrass = true;
    bool g_grassBeforeWinter = true;
    bool g_winterHudMap = true;
    bool g_winterDecorEnabled = true;
    int  g_prevFistStyle = 0;
    int  g_prevMascotStyle = 0;
    int  g_prevMapStyle = 4;
    int  g_prevMinimapStyle = 3;
    bool g_winterBootSynced = false;
    int  g_snowAmountPreset = 1; // 0=Light (0.35), 1=Normal (0.50), 2=Heavy (0.85)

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

    std::string GetGameRootDir()
    {
        char exePath[MAX_PATH] = { 0 };
        GetModuleFileNameA(NULL, exePath, MAX_PATH);
        char* slash = strrchr(exePath, '\\');
        if (slash) *(slash + 1) = '\0';
        return std::string(exePath);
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

    std::string GetModManagerIniPath()
    {
        HMODULE hSelf = nullptr;
        GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&GetModManagerIniPath),
            &hSelf);
        if (hSelf)
        {
            char modPath[MAX_PATH] = { 0 };
            if (GetModuleFileNameA(hSelf, modPath, MAX_PATH) > 0)
            {
                char* slash = strrchr(modPath, '\\');
                if (slash)
                {
                    *(slash + 1) = '\0';
                    return std::string(modPath) + "ModManager.ini";
                }
            }
        }
        return GetGameRootDir() + "modloader\\ASI mods (by moduri.ro)\\ModManager\\ModManager.ini";
    }

    std::string GetProperShadersSettingsDir()
    {
        std::string baseIni = GetProperShadersBaseIniPath();
        if (baseIni.empty()) return "";
        size_t pos = baseIni.find_last_of("\\/");
        if (pos == std::string::npos) return "";
        return baseIni.substr(0, pos + 1);
    }

    std::string ReadProperShadersIniValue(const std::string& path, const char* section, const char* key, const char* defVal)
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

    bool UpdateProperShadersIniKey(const std::string& path, const char* section, const char* key, const char* newVal)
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
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        for (const auto& l : lines)
            out << l << "\r\n";
        return out.good();
    }

    bool HasProperShadersSnowSupport()
    {
        const std::string dir = GetProperShadersSettingsDir();
        if (dir.empty()) return false;
        const std::string extrasPath = dir + "ProperShaders - Extras.ini";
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
        const std::string mmIni = GetModManagerIniPath();
        if (mmIni.empty()) return;
        std::ofstream out(mmIni, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        out << "[Season]\r\n"
            << "AutoDisableGrass=" << (g_autoDisableGrass ? 1 : 0) << "\r\n"
            << "GrassBeforeWinter=" << (g_grassBeforeWinter ? 1 : 0) << "\r\n"
            << "WinterHudMap=" << (g_winterHudMap ? 1 : 0) << "\r\n"
            << "WinterDecor=" << (g_winterDecorEnabled ? 1 : 0) << "\r\n"
            << "PrevFistStyle=" << g_prevFistStyle << "\r\n"
            << "PrevMascotStyle=" << g_prevMascotStyle << "\r\n"
            << "PrevMapStyle=" << g_prevMapStyle << "\r\n"
            << "PrevMinimapStyle=" << g_prevMinimapStyle << "\r\n";
    }

    void LoadModManagerSeasonIni()
    {
        const std::string mmIni = GetModManagerIniPath();
        if (mmIni.empty()) return;
        g_autoDisableGrass  = (ReadProperShadersIniValue(mmIni, "Season", "AutoDisableGrass",  "1") != "0");
        g_grassBeforeWinter = (ReadProperShadersIniValue(mmIni, "Season", "GrassBeforeWinter", "1") != "0");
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

        const std::string dir = GetProperShadersSettingsDir();
        if (!dir.empty() && g_psSnowSupported)
        {
            const std::string extrasIni = dir + "ProperShaders - Extras.ini";
            const std::string lightIni  = dir + "ProperShaders - Lighting.ini";

            g_winterActive       = (ReadProperShadersIniValue(extrasIni, "SnowCoverage", "Enabled", "0") != "0");
            g_snowfallEnabled    = (ReadProperShadersIniValue(extrasIni, "Snowfall", "Enabled", "0") != "0");
            g_parkedCarsSnow     = (ReadProperShadersIniValue(extrasIni, "SnowCoverage", "ParkedCars", "1") != "0");
            g_roofShelterEnabled = (ReadProperShadersIniValue(lightIni,  "Skylight", "Enabled", "1") != "0");

            const float amt = static_cast<float>(atof(ReadProperShadersIniValue(extrasIni, "SnowCoverage", "Amount", "0.5").c_str()));
            if (amt < 0.42f)      g_snowAmountPreset = 0;
            else if (amt > 0.68f) g_snowAmountPreset = 2;
            else                  g_snowAmountPreset = 1;
        }
        g_seasonStateSynced = true;
    }

    bool ApplySeasonSettings(bool winter, const char* toastMsg = nullptr, bool announceChat = false)
    {
        const std::string dir = GetProperShadersSettingsDir();
        if (!g_seasonStateSynced)
            SyncSeasonStateFromIni();

        if (dir.empty() || !HasProperShadersSnowSupport())
        {
            ShowToast("Requires Proper Shaders 12-26+");
            return false;
        }

        const std::string extrasIni = dir + "ProperShaders - Extras.ini";
        const std::string lightIni  = dir + "ProperShaders - Lighting.ini";

        if (winter)
        {
            // Remember user's grass state before entering Winter so Summer restores it cleanly
            if (!g_winterActive && IsGrassModAvailable())
            {
                g_grassBeforeWinter = IsGrassModEnabled();
            }
            if (g_autoDisableGrass && IsGrassModAvailable())
                SetGrassModEnabled(false);

            const char* amtStr = (g_snowAmountPreset == 0) ? "0.35" : ((g_snowAmountPreset == 2) ? "0.85" : "0.50");
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "Enabled", "1");
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "Amount", amtStr);
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "UseSkylightMask", g_roofShelterEnabled ? "1" : "0");
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "ParkedCars", g_parkedCarsSnow ? "1" : "0");
            UpdateProperShadersIniKey(extrasIni, "Snowfall", "Enabled", g_snowfallEnabled ? "1" : "0");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "Enabled", g_roofShelterEnabled ? "1" : "0");
        }
        else
        {
            UpdateProperShadersIniKey(extrasIni, "SnowCoverage", "Enabled", "0");
            UpdateProperShadersIniKey(extrasIni, "Snowfall", "Enabled", "0");
            UpdateProperShadersIniKey(lightIni,  "Skylight", "Enabled", "0");

            if (g_autoDisableGrass && IsGrassModAvailable() && g_grassBeforeWinter)
            {
                SetGrassModEnabled(true);
            }
        }

        SaveModManagerSeasonIni();
        g_winterActive = winter;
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

        const int targetMainH  = std::clamp(static_cast<int>(21.0f * uiScale + 0.5f), 13, 70);
        const int targetTitleH = std::clamp(static_cast<int>(24.0f * uiScale + 0.5f), 15, 80);
        const int targetSmallH = std::clamp(static_cast<int>(17.0f * uiScale + 0.5f), 11, 60);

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

    std::string TruncateTextToWidth(ID3DXFont* pFont, const std::string& text, float maxW)
    {
        if (!pFont || text.empty() || maxW <= 8.0f)
            return text;

        RECT rc = { 0, 0, 0, 0 };
        pFont->DrawTextA(nullptr, text.c_str(), -1, &rc, DT_CALCRECT | DT_SINGLELINE, 0);
        if (static_cast<float>(rc.right - rc.left) <= maxW)
            return text;

        std::string trimmed = text;
        while (trimmed.size() > 1)
        {
            trimmed.pop_back();
            std::string candidate = trimmed + "...";
            RECT rcTry = { 0, 0, 0, 0 };
            pFont->DrawTextA(nullptr, candidate.c_str(), -1, &rcTry, DT_CALCRECT | DT_SINGLELINE, 0);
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

        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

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
            pSmallFont->DrawTextA(nullptr, "RESTART", -1, &rcTag, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_AMBER);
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
            pFont->DrawTextA(nullptr, displayName.c_str(), -1, &rcName,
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

        DrawUtils::DrawRoundedRect(pDevice, x, y, w, h, rad, bgCol);
        DrawUtils::DrawRoundedBorder(pDevice, x, y, w, h, rad, 1.0f * uiScale, borCol);

        if (pFont && text)
        {
            RECT rc = { static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + w), static_cast<LONG>(y + h) };
            pFont->DrawTextA(nullptr, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hovered ? COL_TEXT : COL_TEXT2);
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
            pSmallFont->DrawTextA(nullptr, buf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
    }

    void CmdModManager(const char*)
    {
        if (SettingsMenu::IsOpen() && !g_winterView)
        {
            SettingsMenu::Close();
        }
        else
        {
            g_lowFpsView = false;
            g_fixesView = false;
            g_winterView = false;
            ModuriNav::CloseAnyOpenMenu(ModuriNav::ModuriTab::ModManager);
            SettingsMenu::Open();
        }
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
            g_lowFpsView = false;
            g_fixesView = false;
            g_winterView = false;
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
    TryRegisterSampCommand();
}

void SettingsMenu::Shutdown()
{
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

void SettingsMenu::OnLostDevice()
{
    if (g_pMenuSB) { g_pMenuSB->Release(); g_pMenuSB = nullptr; }
    g_menuSbDev = nullptr;
    if (g_pFont)      g_pFont->OnLostDevice();
    if (g_pTitleFont) g_pTitleFont->OnLostDevice();
    if (g_pSmallFont) g_pSmallFont->OnLostDevice();
}

void SettingsMenu::OnResetDevice()
{
    if (g_pFont)      g_pFont->OnResetDevice();
    if (g_pTitleFont) g_pTitleFont->OnResetDevice();
    if (g_pSmallFont) g_pSmallFont->OnResetDevice();
}

void SettingsMenu::Toggle()
{
    if (g_isOpen) Close();
    else Open();
}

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
    g_isOpen = true;
    g_dragging = false;
    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Close()
{
    if (!g_isOpen)
        return;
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
    return GetTickCount() < g_suppressEscUntilTick;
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

extern "C" __declspec(dllexport) void Moduri_OpenModManagerSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = false;
    g_winterView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenFixesAntiAfkSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = true;
    g_winterView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenLowFpsSettings(float x, float y)
{
    g_lowFpsView = true;
    g_fixesView = false;
    g_winterView = false;
    SettingsMenu::Open(x, y);
}

extern "C" __declspec(dllexport) void Moduri_OpenSnowSettings(float x, float y)
{
    g_lowFpsView = false;
    g_fixesView = false;
    g_winterView = true;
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
    return psOn || grassOn;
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

    SampUtils::ToggleCursor(true);
    SampUtils::FreezeGameControls(true);
}

void SettingsMenu::Render()
{
    Process();
    if (!g_isOpen)
        return;

    IDirect3DDevice9* pDevice = reinterpret_cast<IDirect3DDevice9* (__cdecl*)()>(0x007F9D50)();
    if (pDevice)
        Render(pDevice);
}

void SettingsMenu::Render(IDirect3DDevice9* pDevice)
{
    Process();
    if (!g_isOpen || !pDevice)
        return;

    D3DVIEWPORT9 vp{};
    pDevice->GetViewport(&vp);
    const float screenW = static_cast<float>(vp.Width);
    const float screenH = static_cast<float>(vp.Height);
    const float uiScale = std::clamp(screenH / 1080.0f, 0.65f, 3.5f);

    EnsureFonts(pDevice, uiScale);

    if (g_pMenuSB && g_menuSbDev != pDevice)
    {
        g_pMenuSB->Release();
        g_pMenuSB = nullptr;
        g_menuSbDev = nullptr;
    }
    if (!g_pMenuSB)
    {
        if (FAILED(pDevice->CreateStateBlock(D3DSBT_ALL, &g_pMenuSB)) || !g_pMenuSB)
            return;
        g_menuSbDev = pDevice;
    }
    g_pMenuSB->Capture();

    D3DMATRIX matWorld{}, matView{}, matProj{};
    pDevice->GetTransform(D3DTS_WORLD, &matWorld);
    pDevice->GetTransform(D3DTS_VIEW, &matView);
    pDevice->GetTransform(D3DTS_PROJECTION, &matProj);

    auto cleanupAndExit = [&]() {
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
    float railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
    float colW = baseColW * colFactor * uiScale;
    float rightAreaOffX = padX + railW + splitGap * 2.0f;
    float rightAreaW = colW * 2.0f + colGap;
    float winW = rightAreaOffX + rightAreaW + padX;
    const float btnH = 42.0f * uiScale;
    const float gap = 9.0f * uiScale;
    const float titleH = 48.0f * uiScale;

    const int maxRows = ModuriNav::GetCompactRailRows(activeTab, 7);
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
        railW = (railCollapsed ? 44.0f : 192.0f) * uiScale;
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
        g_dragging = true;
        g_dragOffX = mouseX - g_winPosX;
        g_dragOffY = mouseY - g_winPosY;
    }
    if (lmbReleased) g_dragging = false;
    if (g_dragging && lmbDown)
    {
        g_winPosX = mouseX - g_dragOffX;
        g_winPosY = mouseY - g_dragOffY;
    }
    g_winPosX = std::clamp(g_winPosX, 4.0f, (std::max)(4.0f, screenW - winW - 4.0f));
    g_winPosY = std::clamp(g_winPosY, 4.0f, (std::max)(4.0f, screenH - winH - 4.0f));

    const float winX = g_winPosX;
    const float winY = g_winPosY;
    const bool uiClicked = lmbClicked && !g_dragging && (s_resizingEdge == 0);
    const bool uiDown = lmbDown && !g_dragging && (s_resizingEdge == 0);

    // Window shadow & Dark OLED background (no full-screen dimming)
    DrawUtils::DrawRoundedRect(pDevice, winX + 4.0f * uiScale, winY + 6.0f * uiScale, winW, winH, 6.0f * uiScale, COL_SHADOW);
    DrawUtils::DrawRoundedRect(pDevice, winX, winY, winW, winH, 6.0f * uiScale, COL_WIN_BG);
    DrawUtils::DrawRoundedBorder(pDevice, winX, winY, winW, winH, 6.0f * uiScale, 1.0f * uiScale, COL_BORDER);

    // Header Title
    RECT rcTitle = {
        static_cast<LONG>(winX + 16.0f * uiScale),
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
        g_pTitleFont->DrawTextA(nullptr, hdrTitle, -1, &rcTitle, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, hdrCol);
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
    DrawUtils::DrawFilledBox(pDevice, winX + 1.0f, winY + titleH, winW - 2.0f, 1.0f, COL_BORDER);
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
            g_pSmallFont->DrawTextA(nullptr, "PERFORMANCE BOOST", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_RED);
        }
        else if (g_fixesView)
        {
            g_pSmallFont->DrawTextA(nullptr, "FAKE ESC & ANTI-AFK", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
            g_pSmallFont->DrawTextA(nullptr, "SAMP FIXES", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }
        else if (g_winterView)
        {
            g_pSmallFont->DrawTextA(nullptr, "CHOOSE SEASON", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
            g_pSmallFont->DrawTextA(nullptr, g_psSnowSupported ? "APPLIES LIVE - NO RESTART" : "PROPER SHADERS 12-26+ REQUIRED", -1, &rcCol2Cap, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, g_psSnowSupported ? COL_GREEN : COL_AMBER);
        }
        else
        {
            g_pSmallFont->DrawTextA(nullptr, "HOTKEYS", -1, &rcCol1Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
            g_pSmallFont->DrawTextA(nullptr, "OPEN MOD SETTINGS", -1, &rcCol2Cap, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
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
        const bool psEnabled = hasPs && IsProperShadersEnabled();
        const bool grassEnabled = hasGrass && IsGrassModEnabled();

        // Top red warning banner across full right area
        const float bannerH = 86.0f * uiScale;
        const DWORD redBg  = D3DCOLOR_ARGB(255, 24, 12, 16);
        const DWORD redBor = D3DCOLOR_ARGB(195, 239, 68, 68);
        DrawUtils::DrawRoundedRect(pDevice, rightX, rowsTopY, rightAreaW, bannerH, 4.0f * uiScale, redBg);
        DrawUtils::DrawRoundedBorder(pDevice, rightX, rowsTopY, rightAreaW, bannerH, 4.0f * uiScale, 1.0f * uiScale, redBor);

        DrawUtils::DrawRoundedRect(pDevice, rightX + 14.0f * uiScale, rowsTopY + 18.0f * uiScale,
                                   10.0f * uiScale, 10.0f * uiScale, 5.0f * uiScale, COL_RED);

        char fpsHdr[96];
        if (g_currentFps > 0)
            sprintf_s(fpsHdr, "Low FPS detected (%d FPS) - Boost your performance", g_currentFps);
        else
            sprintf_s(fpsHdr, "Low FPS? - Boost your performance");

        if (g_pFont)
        {
            RECT rcH = { static_cast<LONG>(rightX + 32.0f * uiScale), static_cast<LONG>(rowsTopY + 10.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(rowsTopY + 34.0f * uiScale) };
            g_pFont->DrawTextA(nullptr, fpsHdr, -1, &rcH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_RED);
        }
        if (g_pSmallFont)
        {
            RECT rcB = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(rowsTopY + 38.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(rowsTopY + bannerH - 8.0f * uiScale) };
            g_pSmallFont->DrawTextA(nullptr, "Disable heavy graphics mods below for higher FPS. Re-enable anytime in Mod Commands -> Performance / FPS.", -1, &rcB, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
        }

        // Toggle rows (ONLY for mods actually installed!)
        float curY = rowsTopY + bannerH + 14.0f * uiScale;
        const float rowH = 58.0f * uiScale;

        auto drawPerfToggleRow = [&](const char* title, const char* desc, bool enabled, bool pendingRestart) -> bool {
            const bool hov = (mouseX >= rightX && mouseX <= rightX + rightAreaW && mouseY >= curY && mouseY <= curY + rowH);
            const DWORD bg = (hov && uiDown) ? COL_BTN_ACT : (hov ? COL_BTN_H : COL_PANEL);
            const DWORD bor = hov ? D3DCOLOR_ARGB(255, 62, 64, 88) : COL_BORDER;
            DrawUtils::DrawRoundedRect(pDevice, rightX, curY, rightAreaW, rowH, 4.0f * uiScale, bg);
            DrawUtils::DrawRoundedBorder(pDevice, rightX, curY, rightAreaW, rowH, 4.0f * uiScale, 1.0f * uiScale, bor);

            const float swW = 54.0f * uiScale;
            const float swH = 26.0f * uiScale;
            const float swX = rightX + rightAreaW - swW - 14.0f * uiScale;
            const float swY = curY + (rowH - swH) * 0.5f;
            const DWORD pillBg  = enabled ? D3DCOLOR_ARGB(255, 22, 68, 42) : D3DCOLOR_ARGB(255, 42, 22, 28);
            const DWORD pillBor = enabled ? COL_GREEN : D3DCOLOR_ARGB(255, 95, 50, 58);
            const DWORD pillTxt = enabled ? COL_GREEN : COL_MUTED;
            DrawUtils::DrawRoundedRect(pDevice, swX, swY, swW, swH, 4.0f * uiScale, pillBg);
            DrawUtils::DrawRoundedBorder(pDevice, swX, swY, swW, swH, 4.0f * uiScale, 1.0f * uiScale, pillBor);

            if (g_pSmallFont)
            {
                RECT rcPill = { static_cast<LONG>(swX), static_cast<LONG>(swY), static_cast<LONG>(swX + swW), static_cast<LONG>(swY + swH) };
                g_pSmallFont->DrawTextA(nullptr, enabled ? "ON" : "OFF", -1, &rcPill, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, pillTxt);
            }

            const float textRight = swX - 12.0f * uiScale;
            if (g_pFont)
            {
                RECT rcT = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(curY + 8.0f * uiScale), static_cast<LONG>(textRight), static_cast<LONG>(curY + 30.0f * uiScale) };
                g_pFont->DrawTextA(nullptr, title, -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, enabled ? COL_TEXT : COL_MUTED);
            }
            if (g_pSmallFont)
            {
                RECT rcD = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(curY + 32.0f * uiScale), static_cast<LONG>(textRight), static_cast<LONG>(curY + rowH - 6.0f * uiScale) };
                g_pSmallFont->DrawTextA(nullptr, desc, -1, &rcD, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, pendingRestart ? COL_AMBER : COL_MUTED);
            }

            curY += rowH + 10.0f * uiScale;
            return hov && uiClicked;
        };

        if (hasPs)
        {
            const bool psPending = g_psInitialCaptured && (psEnabled != g_psInitialEnabled);
            const char* psDesc = psPending
                ? "Saved to ProperShaders - Base.ini - restart GTA SA to apply."
                : "Heavy GPU shaders (ProperShaders - Base.ini). Requires game restart.";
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
            const char* grassDesc = "3D foliage & wind grass (EnhancedGrass.ini). Applies live - no restart needed.";
            if (drawPerfToggleRow("3D Grass", grassDesc, grassEnabled, false))
            {
                if (SetGrassModEnabled(!grassEnabled))
                    ShowToast(!grassEnabled ? "3D Grass enabled" : "3D Grass disabled");
                else
                    ShowToast("Save failed");
            }
        }

        if (!hasPs && !hasGrass)
        {
            DrawUtils::DrawRoundedRect(pDevice, rightX, curY, rightAreaW, rowH, 4.0f * uiScale, COL_PANEL);
            DrawUtils::DrawRoundedBorder(pDevice, rightX, curY, rightAreaW, rowH, 4.0f * uiScale, 1.0f * uiScale, COL_BORDER);
            if (g_pSmallFont)
            {
                RECT rcNone = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(curY), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(curY + rowH) };
                g_pSmallFont->DrawTextA(nullptr, "No heavy graphics mods (Proper Shaders / 3D Grass) detected.", -1, &rcNone, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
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
                g_pFont->DrawTextA(nullptr, "Game Restart Required", -1, &rcRH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_AMBER);
            }
            if (g_pSmallFont)
            {
                RECT rcRB = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(curY + 38.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(curY + noticeH) };
                g_pSmallFont->DrawTextA(nullptr, "Your Proper Shaders change has been saved. Please restart GTA SA / SA-MP for it to take effect.", -1, &rcRB, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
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

        auto drawFixToggle = [&](const char* label, bool val, bool avail, float x, float y) -> bool {
            const bool hov = avail && (mouseX >= x && mouseX <= x + colW && mouseY >= y && mouseY <= y + btnH);
            const DWORD bg = !avail ? D3DCOLOR_ARGB(255, 8, 8, 12) : ((hov && uiDown) ? COL_BTN_ACT : (hov ? COL_BTN_H : COL_BTN));
            const DWORD bor = hov ? D3DCOLOR_ARGB(255, 62, 64, 88) : COL_BORDER;
            DrawUtils::DrawRoundedRect(pDevice, x, y, colW, btnH, 3.0f * uiScale, bg);
            DrawUtils::DrawRoundedBorder(pDevice, x, y, colW, btnH, 3.0f * uiScale, 1.0f * uiScale, bor);

            const float swW = 36.0f * uiScale, swH = 18.0f * uiScale;
            const float swX = x + colW - swW - 12.0f * uiScale;
            const float swY = y + (btnH - swH) * 0.5f;
            if (avail)
            {
                DrawUtils::DrawRoundedRect(pDevice, swX, swY, swW, swH, swH * 0.5f, val ? COL_PURPLE : D3DCOLOR_ARGB(255, 28, 28, 40));
                DrawUtils::DrawRoundedBorder(pDevice, swX, swY, swW, swH, swH * 0.5f, 1.0f * uiScale, val ? D3DCOLOR_ARGB(255, 167, 139, 250) : D3DCOLOR_ARGB(255, 47, 47, 66));
                const float knobD = swH - 4.0f * uiScale;
                const float knobX = val ? (swX + swW - knobD - 2.0f * uiScale) : (swX + 2.0f * uiScale);
                DrawUtils::DrawRoundedRect(pDevice, knobX, swY + 2.0f * uiScale, knobD, knobD, knobD * 0.5f, COL_TEXT);
            }
            if (g_pFont)
            {
                RECT rc = { static_cast<LONG>(x + 12.0f * uiScale), static_cast<LONG>(y), static_cast<LONG>(swX - 8.0f * uiScale), static_cast<LONG>(y + btnH) };
                g_pFont->DrawTextA(nullptr, label, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, !avail ? D3DCOLOR_ARGB(110, 154, 154, 176) : (hov ? COL_TEXT : COL_TEXT2));
            }
            return hov && uiClicked;
        };

        // Column 1: FakeESC & Anti-AFK
        const bool hasFake = !fakeEscIni.empty();
        float c1y = rowsTopY;
        const bool antiAfk = ReadIniBool(fakeEscIni, "FakeESC", "AntiAfk", true);
        if (drawFixToggle("Anti-AFK (Background)", antiAfk, hasFake, col1X, c1y))
        {
            WriteIniBool(fakeEscIni, "FakeESC", "AntiAfk", !antiAfk);
            SyncSampfuncsAntipause(!antiAfk);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        c1y += btnH + gap;

        const bool transEsc = ReadIniBool(fakeEscIni, "FakeESC", "TransparentEsc", true);
        if (drawFixToggle("Transparent ESC Menu", transEsc, hasFake, col1X, c1y))
        {
            WriteIniBool(fakeEscIni, "FakeESC", "TransparentEsc", !transEsc);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        c1y += btnH + gap;

        const bool muteInactive = ReadIniBool(fakeEscIni, "FakeESC", "MuteAudioWhenInactive", true);
        if (drawFixToggle("Mute When Inactive", muteInactive, hasFake, col1X, c1y))
        {
            WriteIniBool(fakeEscIni, "FakeESC", "MuteAudioWhenInactive", !muteInactive);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        c1y += btnH + gap;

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
        if (drawFixToggle("Modern Kill Feed", kfEnabled, hasKf, col1X, c1y))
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
        c1y += btnH + gap;

        // Column 2: SampFixes
        const bool hasSf = !sampFixIni.empty();
        float c2y = rowsTopY;
        const bool weapBack = ReadIniBool(sampFixIni, "VisualFix", "WeaponsOnBack", true);
        if (drawFixToggle("Weapons on Back", weapBack, hasSf, col2X, c2y))
        {
            WriteIniBool(sampFixIni, "VisualFix", "WeaponsOnBack", !weapBack);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        c2y += btnH + gap;

        const bool radioOff = ReadIniBool(sampFixIni, "AudioFix", "DefaultRadioOff", true);
        if (drawFixToggle("Auto Radio Off", radioOff, hasSf, col2X, c2y))
        {
            WriteIniBool(sampFixIni, "AudioFix", "DefaultRadioOff", !radioOff);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        c2y += btnH + gap;

        HMODULE hSf = GetModuleHandleA("SampFixes.asi");
        if (!hSf) hSf = GetModuleHandleA("SampFixes");

        bool infRun = ReadIniBool(sampFixIni, "GameplayFix", "InfiniteRun", true);
        if (hSf)
        {
            using IsInfRunFn = bool(*)();
            if (auto fn = reinterpret_cast<IsInfRunFn>(GetProcAddress(hSf, "Moduri_IsInfiniteRunEnabled")))
                infRun = fn();
        }
        if (drawFixToggle("Infinite Run", infRun, (hSf != nullptr || hasSf), col2X, c2y))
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
        c2y += btnH + gap;

        const bool carFps = ReadIniBool(sampFixIni, "VisualFix", "CarSpeedFpsFix", true);
        if (drawFixToggle("Car Speed FPS Fix", carFps, hasSf, col2X, c2y))
        {
            WriteIniBool(sampFixIni, "VisualFix", "CarSpeedFpsFix", !carFps);
            g_fixesRestartDirty = true;
            ShowToast("Saved - Restart game");
        }
        c2y += btnH + gap;

        bool unlock100 = ReadIniBool(sampFixIni, "VisualFix", "UnlockFpsLimit", true);
        if (hSf)
        {
            using IsUnlockFn = bool(*)();
            if (auto fn = reinterpret_cast<IsUnlockFn>(GetProcAddress(hSf, "Moduri_IsUnlockFpsLimitEnabled")))
                unlock100 = fn();
        }
        if (drawFixToggle("Unlock 100+ FPS", unlock100, (hSf != nullptr || hasSf), col2X, c2y))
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
        c2y += btnH + gap;

        // Amber Restart Notice Banner (same clean style as LOW FPS? view)
        const float noticeY = (std::max)(c1y, c2y) + 4.0f * uiScale;
        const float noticeH = 66.0f * uiScale;
        const DWORD cardBg  = g_fixesRestartDirty ? D3DCOLOR_ARGB(255, 28, 22, 12) : COL_PANEL;
        const DWORD cardBor = g_fixesRestartDirty ? D3DCOLOR_ARGB(195, 245, 158, 11) : COL_BORDER;
        const DWORD dotCol  = g_fixesRestartDirty ? COL_AMBER : COL_PURPLE;
        DrawUtils::DrawRoundedRect(pDevice, rightX, noticeY, rightAreaW, noticeH, 4.0f * uiScale, cardBg);
        DrawUtils::DrawRoundedBorder(pDevice, rightX, noticeY, rightAreaW, noticeH, 4.0f * uiScale, 1.0f * uiScale, cardBor);
        DrawUtils::DrawRoundedRect(pDevice, rightX + 14.0f * uiScale, noticeY + 15.0f * uiScale, 10.0f * uiScale, 10.0f * uiScale, 5.0f * uiScale, dotCol);
        if (g_pFont)
        {
            RECT rcRH = { static_cast<LONG>(rightX + 32.0f * uiScale), static_cast<LONG>(noticeY + 8.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(noticeY + 32.0f * uiScale) };
            g_pFont->DrawTextA(nullptr, g_fixesRestartDirty ? "Game Restart Required" : "Startup Patches (FakeESC & SampFixes)", -1, &rcRH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, g_fixesRestartDirty ? COL_AMBER : COL_TEXT);
        }
        if (g_pSmallFont)
        {
            RECT rcRB = { static_cast<LONG>(rightX + 14.0f * uiScale), static_cast<LONG>(noticeY + 34.0f * uiScale), static_cast<LONG>(rightX + rightAreaW - 14.0f * uiScale), static_cast<LONG>(noticeY + noticeH - 4.0f * uiScale) };
            g_pSmallFont->DrawTextA(nullptr,
                g_fixesRestartDirty
                    ? "Changes saved to .ini. Restart GTA SA / SA-MP for them to take effect."
                    : "These options patch GTA SA at startup and require a game restart when changed.",
                -1, &rcRB, DT_LEFT | DT_TOP | DT_WORDBREAK, COL_TEXT2);
        }

        // Bottom Action Row for Fixes & Anti-AFK view
        if (DrawSnowyButton(pDevice, g_pFont, "Back to Commands", col1X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_fixesView = false;
        }
        if (DrawSnowyButton(pDevice, g_pFont, "Close", col2X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }
    }
    else if (g_winterView)
    {
        if (!g_seasonStateSynced)
            SyncSeasonStateFromIni();
        EnsureSeasonTextures(pDevice);

        // 1. Hero 2-Card Visual Season Selector (SUMMER | WINTER)
        const float cardH = 114.0f * uiScale;
        const float cardY = rowsTopY;

        auto drawSeasonCard = [&](float cx, bool isWinterCard, IDirect3DTexture9* pTex,
                                  const char* title, const char* subtitle) -> bool
        {
            const bool active = (g_winterActive == isWinterCard);
            const bool hov = (mouseX >= cx && mouseX <= cx + colW && mouseY >= cardY && mouseY <= cardY + cardH);
            const DWORD accent = isWinterCard ? COL_ICE : COL_AMBER;
            const DWORD borCol = active
                ? accent
                : (hov ? D3DCOLOR_ARGB(255, 92, 96, 128) : COL_BORDER);
            const float borW = active ? (2.0f * uiScale) : (1.0f * uiScale);

            // Base frame
            DrawUtils::DrawRoundedRect(pDevice, cx, cardY, colW, cardH, 5.0f * uiScale, COL_PANEL);

            // Artwork banner
            const float padImg = 2.0f * uiScale;
            const float ix = cx + padImg;
            const float iy = cardY + padImg;
            const float iw = colW - padImg * 2.0f;
            const float ih = cardH - padImg * 2.0f;
            if (pTex)
            {
                const DWORD imgTint = (active || hov) ? 0xFFFFFFFF : D3DCOLOR_ARGB(175, 210, 214, 226);
                DrawUtils::DrawTexturedQuad(pDevice, pTex, ix, iy, iw, ih, imgTint);
            }
            else
            {
                DrawUtils::DrawGradientBoxV(pDevice, ix, iy, iw, ih,
                    isWinterCard ? D3DCOLOR_ARGB(255, 16, 44, 72) : D3DCOLOR_ARGB(255, 76, 46, 18),
                    D3DCOLOR_ARGB(255, 11, 11, 18));
            }

            // Subtle animated drifting snow sparkles on Winter card
            if (isWinterCard && (active || hov))
            {
                const float tSec = static_cast<float>(GetTickCount() % 60000) * 0.001f;
                for (int s = 0; s < 14; ++s)
                {
                    const float seed = static_cast<float>(s) * 1.61803f;
                    const float fx = fmodf(seed * 0.37f + sinf(tSec * 0.9f + seed * 3.1f) * 0.04f + 1.0f, 1.0f);
                    const float fy = fmodf(seed * 0.53f + tSec * (0.14f + (s % 3) * 0.04f), 0.72f);
                    const float sx = ix + fx * iw;
                    const float sy = iy + fy * ih;
                    const float sz = (1.6f + (s % 3) * 0.6f) * uiScale;
                    const DWORD sc = D3DCOLOR_ARGB(active ? 190 : 120, 224, 244, 255);
                    DrawUtils::DrawRoundedRect(pDevice, sx, sy, sz, sz, sz * 0.5f, sc);
                }
            }

            // Bottom dark gradient scrim for crisp typography
            const float scrimH = cardH * 0.56f;
            DrawUtils::DrawGradientBoxV(pDevice, ix, iy + ih - scrimH, iw, scrimH,
                D3DCOLOR_ARGB(0, 8, 9, 16), D3DCOLOR_ARGB(240, 8, 9, 16));

            // Top-right status badge
            const char* badgeTxt = active ? "ACTIVE" : (hov ? "APPLY" : "SELECT");
            const float badgeW = (active ? 64.0f : 62.0f) * uiScale;
            const float badgeH = 20.0f * uiScale;
            const float bx = cx + colW - badgeW - 10.0f * uiScale;
            const float by = cardY + 10.0f * uiScale;
            const DWORD badgeBg = active
                ? (isWinterCard ? D3DCOLOR_ARGB(230, 14, 58, 86) : D3DCOLOR_ARGB(230, 74, 46, 10))
                : D3DCOLOR_ARGB(195, 11, 11, 18);
            const DWORD badgeBor = active ? accent : D3DCOLOR_ARGB(160, 70, 74, 96);
            DrawUtils::DrawRoundedRect(pDevice, bx, by, badgeW, badgeH, 3.0f * uiScale, badgeBg);
            DrawUtils::DrawRoundedBorder(pDevice, bx, by, badgeW, badgeH, 3.0f * uiScale, 1.0f * uiScale, badgeBor);
            if (g_pSmallFont)
            {
                RECT rcB = { static_cast<LONG>(bx), static_cast<LONG>(by), static_cast<LONG>(bx + badgeW), static_cast<LONG>(by + badgeH) };
                g_pSmallFont->DrawTextA(nullptr, badgeTxt, -1, &rcB, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, active ? accent : COL_TEXT2);
            }

            // Bottom-left title + subtitle
            if (g_pTitleFont)
            {
                RECT rcT = {
                    static_cast<LONG>(cx + 14.0f * uiScale),
                    static_cast<LONG>(cardY + cardH - 48.0f * uiScale),
                    static_cast<LONG>(cx + colW - 14.0f * uiScale),
                    static_cast<LONG>(cardY + cardH - 22.0f * uiScale)
                };
                g_pTitleFont->DrawTextA(nullptr, title, -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, active ? 0xFFFFFFFF : COL_TEXT);
            }
            if (g_pSmallFont)
            {
                RECT rcS = {
                    static_cast<LONG>(cx + 14.0f * uiScale),
                    static_cast<LONG>(cardY + cardH - 24.0f * uiScale),
                    static_cast<LONG>(cx + colW - 14.0f * uiScale),
                    static_cast<LONG>(cardY + cardH - 6.0f * uiScale)
                };
                g_pSmallFont->DrawTextA(nullptr, subtitle, -1, &rcS, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, active ? COL_TEXT2 : COL_MUTED);
            }

            // Crisp outer border on top
            DrawUtils::DrawRoundedBorder(pDevice, cx, cardY, colW, cardH, 5.0f * uiScale, borW, borCol);
            return hov && uiClicked;
        };

        if (drawSeasonCard(col1X, false, g_pSummerTex, "SUMMER", "Classic sunny Los Santos | Max FPS"))
        {
            ApplySeasonSettings(false, "Summer mode active", true);
        }
        if (drawSeasonCard(col2X, true, g_pWinterTex, "WINTER", "Snowy roads, roofs & frost"))
        {
            ApplySeasonSettings(true, "Winter mode active", true);
        }

        // 2. Section Sub-Headers for Fine-Tune Controls
        const float optCapY = cardY + cardH + 10.0f * uiScale;
        const float optTopY = optCapY + 20.0f * uiScale;
        if (g_pSmallFont)
        {
            RECT rcL = { static_cast<LONG>(col1X + 2.0f * uiScale), static_cast<LONG>(optCapY), static_cast<LONG>(col1X + colW), static_cast<LONG>(optCapY + 18.0f * uiScale) };
            RECT rcR = { static_cast<LONG>(col2X + 2.0f * uiScale), static_cast<LONG>(optCapY), static_cast<LONG>(col2X + colW), static_cast<LONG>(optCapY + 18.0f * uiScale) };
            g_pSmallFont->DrawTextA(nullptr, "WINTER EFFECTS", -1, &rcL, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
            g_pSmallFont->DrawTextA(nullptr, "ENVIRONMENT & STATUS", -1, &rcR, DT_LEFT | DT_VCENTER | DT_SINGLELINE, COL_MUTED);
        }

        auto drawSnowflakeIcon = [&](float cx, float cy, float r, DWORD col)
        {
            DrawUtils::Vertex2D lines[36];
            int idx = 0;
            constexpr float kPi = 3.14159265f;
            for (int k = 0; k < 6; ++k)
            {
                const float a = static_cast<float>(k) * (kPi / 3.0f);
                const float dx = cosf(a);
                const float dy = sinf(a);
                const float ex = cx + dx * r;
                const float ey = cy + dy * r;
                lines[idx++] = { cx, cy, 0.0f, 1.0f, col };
                lines[idx++] = { ex, ey, 0.0f, 1.0f, col };

                // Small V-branch near tip
                const float bx = cx + dx * (r * 0.62f);
                const float by = cy + dy * (r * 0.62f);
                const float br = r * 0.34f;
                const float a1 = a + 0.65f;
                const float a2 = a - 0.65f;
                lines[idx++] = { bx, by, 0.0f, 1.0f, col };
                lines[idx++] = { bx + cosf(a1) * br, by + sinf(a1) * br, 0.0f, 1.0f, col };
                lines[idx++] = { bx, by, 0.0f, 1.0f, col };
                lines[idx++] = { bx + cosf(a2) * br, by + sinf(a2) * br, 0.0f, 1.0f, col };
            }
            DrawUtils::SetFlatStageState(pDevice);
            pDevice->DrawPrimitiveUP(D3DPT_LINELIST, idx / 2, lines, sizeof(DrawUtils::Vertex2D));
        };

        auto drawSeasonToggle = [&](float tx, float ty, const char* title, const char* desc,
                                    bool val, bool withSnowflakeIcon = false) -> bool
        {
            const bool hov = (mouseX >= tx && mouseX <= tx + colW && mouseY >= ty && mouseY <= ty + btnH);
            const DWORD bg  = (hov && uiDown) ? COL_BTN_ACT : (hov ? COL_BTN_H : COL_BTN);
            const DWORD bor = val
                ? D3DCOLOR_ARGB(185, 56, 189, 248)
                : (withSnowflakeIcon
                    ? (hov ? COL_ICE : D3DCOLOR_ARGB(130, 56, 189, 248))
                    : (hov ? D3DCOLOR_ARGB(255, 72, 74, 98) : COL_BORDER));
            DrawUtils::DrawRoundedRect(pDevice, tx, ty, colW, btnH, 3.0f * uiScale, bg);
            DrawUtils::DrawRoundedBorder(pDevice, tx, ty, colW, btnH, 3.0f * uiScale, 1.0f * uiScale, bor);

            const float pillW = 46.0f * uiScale;
            const float pillH = 22.0f * uiScale;
            const float px = tx + colW - pillW - 10.0f * uiScale;
            const float py = ty + (btnH - pillH) * 0.5f;
            DrawUtils::DrawRoundedRect(pDevice, px, py, pillW, pillH, 3.0f * uiScale,
                val ? D3DCOLOR_ARGB(255, 16, 44, 62) : COL_ROW_SEL);
            DrawUtils::DrawRoundedBorder(pDevice, px, py, pillW, pillH, 3.0f * uiScale, 1.0f * uiScale,
                val ? COL_ICE : COL_BORDER);

            float textLeftX = tx + 12.0f * uiScale;
            if (withSnowflakeIcon)
            {
                const float iconBox = 26.0f * uiScale;
                const float ibx = tx + 9.0f * uiScale;
                const float iby = ty + (btnH - iconBox) * 0.5f;
                DrawUtils::DrawRoundedRect(pDevice, ibx, iby, iconBox, iconBox, 4.0f * uiScale,
                    val ? D3DCOLOR_ARGB(255, 16, 48, 70) : D3DCOLOR_ARGB(255, 14, 24, 36));
                DrawUtils::DrawRoundedBorder(pDevice, ibx, iby, iconBox, iconBox, 4.0f * uiScale, 1.0f * uiScale,
                    val ? COL_ICE : D3DCOLOR_ARGB(140, 56, 189, 248));
                drawSnowflakeIcon(ibx + iconBox * 0.5f, iby + iconBox * 0.5f, 8.0f * uiScale,
                    val ? COL_ICE : D3DCOLOR_ARGB(220, 150, 210, 240));
                textLeftX = ibx + iconBox + 10.0f * uiScale;
            }

            float rightLimit = px - 8.0f * uiScale;

            if (g_pSmallFont)
            {
                RECT rcP = { static_cast<LONG>(px), static_cast<LONG>(py), static_cast<LONG>(px + pillW), static_cast<LONG>(py + pillH) };
                g_pSmallFont->DrawTextA(nullptr, val ? "ON" : "OFF", -1, &rcP, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, val ? COL_ICE : COL_MUTED);

                const float labelW = (std::max)(40.0f * uiScale, rightLimit - textLeftX);
                std::string fitT = TruncateTextToWidth(g_pSmallFont, title, labelW);
                std::string fitD = TruncateTextToWidth(g_pSmallFont, desc, labelW);
                RECT rcT = { static_cast<LONG>(textLeftX), static_cast<LONG>(ty + 4.0f * uiScale), static_cast<LONG>(rightLimit), static_cast<LONG>(ty + 21.0f * uiScale) };
                RECT rcD = { static_cast<LONG>(textLeftX), static_cast<LONG>(ty + 21.0f * uiScale), static_cast<LONG>(rightLimit), static_cast<LONG>(ty + 38.0f * uiScale) };
                g_pSmallFont->DrawTextA(nullptr, fitT.c_str(), -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
                g_pSmallFont->DrawTextA(nullptr, fitD.c_str(), -1, &rcD, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, (withSnowflakeIcon && !val) ? D3DCOLOR_ARGB(255, 130, 195, 230) : COL_MUTED);
            }
            return hov && uiClicked;
        };

        // Left column: Falling Snow (with crisp snowflake icon), Roof Shelter, Snow Coverage Intensity
        float w1y = optTopY;
        if (drawSeasonToggle(col1X, w1y, "Falling Snow",
                             g_snowfallEnabled ? "Snowflakes active in sky" : "Click to enable falling snow",
                             g_snowfallEnabled, true))
        {
            g_snowfallEnabled = !g_snowfallEnabled;
            if (g_winterActive)
            {
                ApplySeasonSettings(true, g_snowfallEnabled ? "Falling snow ON" : "Falling snow OFF");
                if (g_snowfallEnabled)
                    SampUtils::AddChatMessage("{8B5CF6}[moduri.ro] {E8E8F0}Tip: use {38BDF8}/setw 0 {E8E8F0}or {38BDF8}/setw 2 {E8E8F0}for calm, slow-falling snow.", 0xFFFFFFFF);
            }
            else
                ShowToast(g_snowfallEnabled ? "Falling snow ON (switch to Winter)" : "Falling snow OFF");
        }
        w1y += btnH + gap;

        if (drawSeasonToggle(col1X, w1y, "Roof & Bridge Shelter", "Blocks snow under roofs (Skylight)", g_roofShelterEnabled))
        {
            g_roofShelterEnabled = !g_roofShelterEnabled;
            if (g_winterActive)
                ApplySeasonSettings(true, g_roofShelterEnabled ? "Roof shelter ON" : "Roof shelter OFF");
            else
                ShowToast("Saved");
        }
        w1y += btnH + gap;

        // 3-step Snow Coverage Amount selector (Light / Normal / Heavy)
        {
            DrawUtils::DrawRoundedRect(pDevice, col1X, w1y, colW, btnH, 3.0f * uiScale, COL_PANEL);
            DrawUtils::DrawRoundedBorder(pDevice, col1X, w1y, colW, btnH, 3.0f * uiScale, 1.0f * uiScale, COL_BORDER);
            if (g_pSmallFont)
            {
                RECT rcLbl = { static_cast<LONG>(col1X + 12.0f * uiScale), static_cast<LONG>(w1y), static_cast<LONG>(col1X + 116.0f * uiScale), static_cast<LONG>(w1y + btnH) };
                g_pSmallFont->DrawTextA(nullptr, "Snow Depth", -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
            const char* labels[3] = { "Light", "Normal", "Heavy" };
            const float segGap = 4.0f * uiScale;
            const float segAreaX = col1X + 112.0f * uiScale;
            const float segAreaW = colW - 120.0f * uiScale;
            const float segW = (segAreaW - segGap * 2.0f) / 3.0f;
            const float segH = 26.0f * uiScale;
            const float segY = w1y + (btnH - segH) * 0.5f;
            for (int k = 0; k < 3; ++k)
            {
                const float sx = segAreaX + static_cast<float>(k) * (segW + segGap);
                const bool sel = (g_snowAmountPreset == k);
                const bool hov = (mouseX >= sx && mouseX <= sx + segW && mouseY >= segY && mouseY <= segY + segH);
                DrawUtils::DrawRoundedRect(pDevice, sx, segY, segW, segH, 3.0f * uiScale,
                    sel ? D3DCOLOR_ARGB(255, 16, 44, 62) : (hov ? COL_BTN_H : COL_BTN));
                DrawUtils::DrawRoundedBorder(pDevice, sx, segY, segW, segH, 3.0f * uiScale, 1.0f * uiScale,
                    sel ? COL_ICE : COL_BORDER);
                if (g_pSmallFont)
                {
                    RECT rcK = { static_cast<LONG>(sx), static_cast<LONG>(segY), static_cast<LONG>(sx + segW), static_cast<LONG>(segY + segH) };
                    g_pSmallFont->DrawTextA(nullptr, labels[k], -1, &rcK, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, sel ? COL_ICE : COL_TEXT2);
                }
                if (hov && uiClicked)
                {
                    g_snowAmountPreset = k;
                    if (g_winterActive)
                        ApplySeasonSettings(true, "Snow depth updated");
                    else
                        ShowToast("Saved");
                }
            }
        }

        // Right column: Auto-Disable 3D Grass, Snow on Parked Cars, Live Status Card
        float w2y = optTopY;
        if (drawSeasonToggle(col2X, w2y, "Auto-Disable 3D Grass", "Hides green grass in Winter, restores in Summer", g_autoDisableGrass))
        {
            g_autoDisableGrass = !g_autoDisableGrass;
            if (g_winterActive && IsGrassModAvailable())
            {
                if (g_autoDisableGrass)
                {
                    g_grassBeforeWinter = IsGrassModEnabled();
                    SetGrassModEnabled(false);
                }
                else if (g_grassBeforeWinter)
                {
                    SetGrassModEnabled(true);
                }
            }
            SaveModManagerSeasonIni();
            ShowToast("Saved");
        }
        w2y += btnH + gap;

        if (drawSeasonToggle(col2X, w2y, "Winter HUD & Map", "Sets Winter fist, M map & 3D minimap", g_winterHudMap))
        {
            g_winterHudMap = !g_winterHudMap;
            SaveModManagerSeasonIni();
            SyncWinterThemeToMods(g_winterActive && g_winterHudMap);
            ShowToast(g_winterHudMap ? "Winter HUD & Map ON" : "Winter HUD & Map OFF");
        }
        w2y += btnH + gap;

        if (drawSeasonToggle(col2X, w2y, "Holiday Lights & Decor", "Shows winter trees, lights & snowmen", g_winterDecorEnabled))
        {
            g_winterDecorEnabled = !g_winterDecorEnabled;
            SaveModManagerSeasonIni();
            ShowToast(g_winterDecorEnabled ? "Holiday decor ON" : "Holiday decor OFF");
        }
        w2y += btnH + gap;

        // Compact Status Card
        {
            const DWORD stBg  = g_psSnowSupported ? COL_PANEL : D3DCOLOR_ARGB(255, 32, 24, 12);
            const DWORD stBor = g_psSnowSupported ? COL_BORDER : COL_AMBER;
            const DWORD stDot = g_psSnowSupported ? (g_winterActive ? COL_ICE : COL_GREEN) : COL_AMBER;
            DrawUtils::DrawRoundedRect(pDevice, col2X, w2y, colW, btnH, 3.0f * uiScale, stBg);
            DrawUtils::DrawRoundedBorder(pDevice, col2X, w2y, colW, btnH, 3.0f * uiScale, 1.0f * uiScale, stBor);
            DrawUtils::DrawRoundedRect(pDevice, col2X + 12.0f * uiScale, w2y + (btnH - 8.0f * uiScale) * 0.5f, 8.0f * uiScale, 8.0f * uiScale, 4.0f * uiScale, stDot);
            if (g_pSmallFont)
            {
                const char* stHead = g_psSnowSupported
                    ? (g_winterActive ? "Winter active (Proper Shaders live)" : "Summer active (Max FPS baseline)")
                    : "Proper Shaders 12-26+ not detected";
                const char* stSub = g_psSnowSupported
                    ? "Falling snow: /snow on | /snow off"
                    : "Install Proper Shaders 12-26 to enable live snow";
                RECT rcSH = { static_cast<LONG>(col2X + 28.0f * uiScale), static_cast<LONG>(w2y + 4.0f * uiScale), static_cast<LONG>(col2X + colW - 10.0f * uiScale), static_cast<LONG>(w2y + 21.0f * uiScale) };
                RECT rcSS = { static_cast<LONG>(col2X + 28.0f * uiScale), static_cast<LONG>(w2y + 21.0f * uiScale), static_cast<LONG>(col2X + colW - 10.0f * uiScale), static_cast<LONG>(w2y + 38.0f * uiScale) };
                g_pSmallFont->DrawTextA(nullptr, stHead, -1, &rcSH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, g_psSnowSupported ? COL_TEXT : COL_AMBER);
                g_pSmallFont->DrawTextA(nullptr, stSub, -1, &rcSS, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }
        }

        // Bottom Action Row for Season Switcher
        if (DrawSnowyButton(pDevice, g_pFont, "Back to /mods", col1X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_winterView = false;
        }
        if (DrawSnowyButton(pDevice, g_pFont, "Close", col2X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }
    }
    else
    {
        // =====================================================================
        // Column 1: Clean Hotkeys + Chat Commands list (borderless, hairline dividers)
        // =====================================================================
        constexpr DWORD COL_LINE_SUB = D3DCOLOR_ARGB(255, 30, 30, 40);
        constexpr DWORD COL_ROW_HOV  = D3DCOLOR_ARGB(255, 16, 16, 26);
        constexpr DWORD COL_CMD_TXT  = D3DCOLOR_ARGB(255, 196, 181, 253); // #C4B5FD soft purple
        constexpr DWORD COL_KEY_BG   = D3DCOLOR_ARGB(255, 24, 25, 36);
        constexpr DWORD COL_KEY_BOR  = D3DCOLOR_ARGB(255, 48, 50, 68);

        const float rowH1 = 40.0f * uiScale;
        const float cmdColW = 108.0f * uiScale;
        float c1y = rowsTopY;

        auto drawKeycap = [&](float kx, float ky, const char* label) -> float {
            ID3DXFont* kFont = g_pFont ? g_pFont : g_pSmallFont;
            float kw = 26.0f * uiScale;
            if (kFont)
            {
                RECT rcCalc = {0, 0, 0, 0};
                kFont->DrawTextA(nullptr, label, -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);
                kw = (std::max)(26.0f * uiScale, static_cast<float>(rcCalc.right - rcCalc.left) + 14.0f * uiScale);
            }
            const float kh = 24.0f * uiScale;
            DrawUtils::DrawRoundedRect(pDevice, kx, ky, kw, kh, 3.0f * uiScale, COL_KEY_BG);
            DrawUtils::DrawRoundedBorder(pDevice, kx, ky, kw, kh, 3.0f * uiScale, 1.0f * uiScale, COL_KEY_BOR);
            if (kFont)
            {
                RECT rcK = { static_cast<LONG>(kx), static_cast<LONG>(ky), static_cast<LONG>(kx + kw), static_cast<LONG>(ky + kh) };
                kFont->DrawTextA(nullptr, label, -1, &rcK, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);
            }
            return kw;
        };

        struct HotkeyEntry { const char* k1; const char* k2; const char* title; const char* sub; const char* copy; };
        std::vector<HotkeyEntry> hotkeys;
        hotkeys.push_back({ "=",   nullptr, "Cruise control",        "Hold current vehicle speed",      "=" });
        hotkeys.push_back({ "M",   nullptr, "Fullscreen map",        "GPS waypoint, zones & radar view","M" });
        if (ModuriNav::IsTabAvailable(ModuriNav::ModuriTab::Borderless, activeTab))
            hotkeys.push_back({ "Alt", "Enter", "Borderless / Windowed", "Instant switch without restarting","Alt+Enter" });

        for (size_t i = 0; i < hotkeys.size(); ++i)
        {
            const auto& h = hotkeys[i];
            const bool hov = (mouseX >= col1X && mouseX <= col1X + colW && mouseY >= c1y && mouseY < c1y + rowH1);
            if (hov)
                DrawUtils::DrawRoundedRect(pDevice, col1X, c1y + 1.0f, colW, rowH1 - 2.0f, 4.0f * uiScale, COL_ROW_HOV);
            else if (i > 0)
                DrawUtils::DrawFilledBox(pDevice, col1X + 4.0f * uiScale, c1y, colW - 8.0f * uiScale, 1.0f, COL_LINE_SUB);

            const float ky = c1y + (rowH1 - 24.0f * uiScale) * 0.5f;
            float kx = col1X + 6.0f * uiScale;
            float w1 = drawKeycap(kx, ky, h.k1);
            if (h.k2)
                drawKeycap(kx + w1 + 4.0f * uiScale, ky, h.k2);

            ID3DXFont* titleFont = g_pFont ? g_pFont : g_pSmallFont;
            if (titleFont)
            {
                const float tx = col1X + cmdColW;
                const float tw = (std::max)(40.0f * uiScale, col1X + colW - tx - 8.0f * uiScale);
                std::string fitTitle = TruncateTextToWidth(titleFont, h.title, tw);
                RECT rcT = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 3.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 21.0f * uiScale) };
                titleFont->DrawTextA(nullptr, fitTitle.c_str(), -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

                if (g_pSmallFont)
                {
                    std::string fitSub = TruncateTextToWidth(g_pSmallFont, h.sub, tw);
                    RECT rcS = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 20.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 37.0f * uiScale) };
                    g_pSmallFont->DrawTextA(nullptr, fitSub.c_str(), -1, &rcS, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }
            }

            if (hov && uiClicked)
            {
                CopyTextToClipboard(h.copy);
                ShowToast("Copied");
            }
            c1y += rowH1;
        }

        // Sub-caption: CHAT COMMANDS
        c1y += 12.0f * uiScale;
        if (g_pSmallFont)
        {
            RECT rcSubCap = { static_cast<LONG>(col1X + 4.0f * uiScale), static_cast<LONG>(c1y), static_cast<LONG>(col1X + colW), static_cast<LONG>(c1y + 18.0f * uiScale) };
            g_pSmallFont->DrawTextA(nullptr, "CHAT COMMANDS", -1, &rcSubCap, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
        }
        c1y += 22.0f * uiScale;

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
            const bool hov = (mouseX >= col1X && mouseX <= col1X + colW && mouseY >= c1y && mouseY < c1y + rowH1);
            if (hov)
                DrawUtils::DrawRoundedRect(pDevice, col1X, c1y + 1.0f, colW, rowH1 - 2.0f, 4.0f * uiScale, COL_ROW_HOV);
            else if (i > 0)
                DrawUtils::DrawFilledBox(pDevice, col1X + 4.0f * uiScale, c1y, colW - 8.0f * uiScale, 1.0f, COL_LINE_SUB);

            ID3DXFont* titleFont = g_pFont ? g_pFont : g_pSmallFont;
            if (titleFont)
            {
                // Draw command in soft purple + optional muted arg (no heavy box)
                RECT rcCmd = { static_cast<LONG>(col1X + 6.0f * uiScale), static_cast<LONG>(c1y), static_cast<LONG>(col1X + cmdColW - 4.0f * uiScale), static_cast<LONG>(c1y + rowH1) };
                titleFont->DrawTextA(nullptr, c.cmd, -1, &rcCmd, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, c.openSnow ? COL_ICE : COL_CMD_TXT);

                if (c.arg[0] && g_pSmallFont)
                {
                    RECT rcMeasure = {0, 0, 0, 0};
                    titleFont->DrawTextA(nullptr, c.cmd, -1, &rcMeasure, DT_CALCRECT | DT_SINGLELINE, 0);
                    float cmdW = static_cast<float>(rcMeasure.right - rcMeasure.left);
                    RECT rcArg = { static_cast<LONG>(col1X + 6.0f * uiScale + cmdW), static_cast<LONG>(c1y), static_cast<LONG>(col1X + cmdColW), static_cast<LONG>(c1y + rowH1) };
                    g_pSmallFont->DrawTextA(nullptr, c.arg, -1, &rcArg, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
                }

                const float tx = col1X + cmdColW;
                const float tw = (std::max)(40.0f * uiScale, col1X + colW - tx - 8.0f * uiScale);
                std::string fitTitle = TruncateTextToWidth(titleFont, c.title, tw);
                RECT rcT = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 3.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 21.0f * uiScale) };
                titleFont->DrawTextA(nullptr, fitTitle.c_str(), -1, &rcT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

                if (g_pSmallFont)
                {
                    std::string fitSub = TruncateTextToWidth(g_pSmallFont, c.sub, tw);
                    RECT rcS = { static_cast<LONG>(tx), static_cast<LONG>(c1y + 20.0f * uiScale), static_cast<LONG>(tx + tw), static_cast<LONG>(c1y + 37.0f * uiScale) };
                    g_pSmallFont->DrawTextA(nullptr, fitSub.c_str(), -1, &rcS, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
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
        // Column 2: Clean Open Mod Settings (borderless 2-col) + Compact Season Card
        // =====================================================================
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
            { "/dmginf",       "Damage Informer", ModuriNav::ModuriTab::DamageInformer, nullptr }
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

        const float cellGap = 10.0f * uiScale;
        const float cellW = (colW - cellGap) * 0.5f;
        const float modRowH = 34.0f * uiScale;
        float c2y = rowsTopY;

        for (int i = 0; i < numShortcuts; i += 2)
        {
            for (int col = 0; col < 2 && (i + col) < numShortcuts; ++col)
            {
                const auto& sc = shortcuts[i + col];
                const float cx = col2X + static_cast<float>(col) * (cellW + cellGap);
                const ModuriNav::DynamicModEntry* dynPtr = sc.dynId ? findDyn(sc.dynId) : nullptr;
                const bool avail = dynPtr ? true : ModuriNav::IsTabAvailable(sc.tab, activeTab);
                const bool hov = avail && (mouseX >= cx && mouseX <= cx + cellW && mouseY >= c2y && mouseY < c2y + modRowH);

                if (hov)
                    DrawUtils::DrawRoundedRect(pDevice, cx, c2y + 1.0f, cellW, modRowH - 2.0f, 4.0f * uiScale, COL_ROW_HOV);
                else if (i > 0)
                    DrawUtils::DrawFilledBox(pDevice, cx + 4.0f * uiScale, c2y, cellW - 8.0f * uiScale, 1.0f, COL_LINE_SUB);

                ID3DXFont* cmdFont = g_pFont ? g_pFont : g_pSmallFont;
                if (cmdFont)
                {
                    const float innerW = cellW - 12.0f * uiScale;
                    RECT rcCmd = { static_cast<LONG>(cx + 6.0f * uiScale), static_cast<LONG>(c2y + 2.0f * uiScale), static_cast<LONG>(cx + cellW - 6.0f * uiScale), static_cast<LONG>(c2y + 18.0f * uiScale) };
                    cmdFont->DrawTextA(nullptr, sc.cmd, -1, &rcCmd, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, avail ? COL_CMD_TXT : COL_MUTED);

                    if (g_pSmallFont)
                    {
                        std::string fitLbl = TruncateTextToWidth(g_pSmallFont, sc.label, innerW);
                        RECT rcLbl = { static_cast<LONG>(cx + 6.0f * uiScale), static_cast<LONG>(c2y + 17.0f * uiScale), static_cast<LONG>(cx + cellW - 6.0f * uiScale), static_cast<LONG>(c2y + modRowH - 1.0f) };
                        g_pSmallFont->DrawTextA(nullptr, fitLbl.c_str(), -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, avail ? COL_TEXT2 : D3DCOLOR_ARGB(140, 154, 154, 176));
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

        // Compact Season Switcher card below Open Mod Settings
        {
            if (!g_seasonStateSynced)
                SyncSeasonStateFromIni();
            const float qsY = c2y + 12.0f * uiScale;
            const float qsH = (std::max)(56.0f * uiScale, actionY - gap - qsY);
            const DWORD qsBg  = g_winterActive ? D3DCOLOR_ARGB(255, 11, 20, 30) : COL_PANEL;
            const DWORD qsBor = g_winterActive ? D3DCOLOR_ARGB(150, 56, 189, 248) : COL_BORDER;
            DrawUtils::DrawRoundedRect(pDevice, col2X, qsY, colW, qsH, 5.0f * uiScale, qsBg);
            DrawUtils::DrawRoundedBorder(pDevice, col2X, qsY, colW, qsH, 5.0f * uiScale, 1.0f * uiScale, qsBor);

            const float padQ = 12.0f * uiScale;
            const float swW = 38.0f * uiScale;
            const float swH = 20.0f * uiScale;
            const float swX = col2X + colW - padQ - swW;
            const float swY = qsY + (qsH - swH) * 0.5f;

            const float badgeW = 58.0f * uiScale;
            const float badgeH = 20.0f * uiScale;
            const float badgeX = swX - 10.0f * uiScale - badgeW;
            const float badgeY = qsY + (qsH - badgeH) * 0.5f;

            // Badge: Summer (amber) or Winter (ice)
            DrawUtils::DrawRoundedRect(pDevice, badgeX, badgeY, badgeW, badgeH, 10.0f * uiScale,
                g_winterActive ? D3DCOLOR_ARGB(40, 56, 189, 248) : D3DCOLOR_ARGB(35, 245, 158, 11));
            DrawUtils::DrawRoundedBorder(pDevice, badgeX, badgeY, badgeW, badgeH, 10.0f * uiScale, 1.0f * uiScale,
                g_winterActive ? D3DCOLOR_ARGB(140, 56, 189, 248) : D3DCOLOR_ARGB(120, 245, 158, 11));
            if (g_pSmallFont)
            {
                RECT rcBadge = { static_cast<LONG>(badgeX), static_cast<LONG>(badgeY), static_cast<LONG>(badgeX + badgeW), static_cast<LONG>(badgeY + badgeH) };
                g_pSmallFont->DrawTextA(nullptr, g_winterActive ? "WINTER" : "SUMMER", -1, &rcBadge, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, g_winterActive ? COL_ICE : COL_AMBER);

                const float txtW = (std::max)(60.0f * uiScale, badgeX - (col2X + padQ) - 8.0f * uiScale);
                ID3DXFont* seasonTitleFont = g_pFont ? g_pFont : g_pSmallFont;
                RECT rcQH = { static_cast<LONG>(col2X + padQ), static_cast<LONG>(qsY + qsH * 0.5f - 18.0f * uiScale), static_cast<LONG>(col2X + padQ + txtW), static_cast<LONG>(qsY + qsH * 0.5f + 1.0f * uiScale) };
                seasonTitleFont->DrawTextA(nullptr, "Season (/snow)", -1, &rcQH, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_TEXT);

                std::string fitQSub = TruncateTextToWidth(g_pSmallFont, "Winter roads, snow & 3D grass", txtW);
                RECT rcQSub = { static_cast<LONG>(col2X + padQ), static_cast<LONG>(qsY + qsH * 0.5f + 1.0f * uiScale), static_cast<LONG>(col2X + padQ + txtW), static_cast<LONG>(qsY + qsH * 0.5f + 18.0f * uiScale) };
                g_pSmallFont->DrawTextA(nullptr, fitQSub.c_str(), -1, &rcQSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
            }

            // Pill switch on right
            const bool swHov = (mouseX >= swX - 4.0f && mouseX <= swX + swW + 4.0f && mouseY >= qsY && mouseY <= qsY + qsH);
            DrawUtils::DrawRoundedRect(pDevice, swX, swY, swW, swH, swH * 0.5f,
                g_winterActive ? COL_ICE : (swHov ? D3DCOLOR_ARGB(255, 52, 54, 72) : D3DCOLOR_ARGB(255, 42, 44, 60)));
            const float knobD = swH - 6.0f * uiScale;
            const float knobX = g_winterActive ? (swX + swW - knobD - 3.0f * uiScale) : (swX + 3.0f * uiScale);
            DrawUtils::DrawRoundedRect(pDevice, knobX, swY + 3.0f * uiScale, knobD, knobD, knobD * 0.5f, D3DCOLOR_ARGB(255, 255, 255, 255));

            if (swHov && uiClicked)
            {
                const bool nextWinter = !g_winterActive;
                ApplySeasonSettings(nextWinter, nextWinter ? "Winter mode active" : "Summer mode active", true);
            }
            else if (uiClicked && mouseX >= col2X && mouseX < swX - 4.0f && mouseY >= qsY && mouseY <= qsY + qsH)
            {
                g_winterView = true;
                g_fixesView = false;
                g_lowFpsView = false;
            }
        }

        // Bottom Action Row for Commands view
        const float halfGap = 8.0f * uiScale;
        const float halfW = (colW - halfGap) * 0.5f;
        if (DrawSnowyButton(pDevice, g_pSmallFont ? g_pSmallFont : g_pFont, "Fixes & Anti-AFK", col1X, actionY, halfW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_fixesView = true;
            g_lowFpsView = false;
        }
        if (DrawSnowyButton(pDevice, g_pSmallFont ? g_pSmallFont : g_pFont, "Performance / FPS", col1X + halfW + halfGap, actionY, halfW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            g_lowFpsView = true;
            g_fixesView = false;
            g_fpsOnOpen = g_currentFps;
        }

        if (DrawSnowyButton(pDevice, g_pFont, "Close", col2X, actionY, colW, btnH,
                            mouseX, mouseY, uiDown, uiClicked, uiScale))
        {
            Close();
            cleanupAndExit();
            return;
        }
    }

    const float footY = winY + winH - 28.0f * uiScale;
    RECT rcFoot = { static_cast<LONG>(rightX), static_cast<LONG>(footY), static_cast<LONG>(rightX + rightAreaW), static_cast<LONG>(footY + 20.0f * uiScale) };
    if (g_pSmallFont)
    {
        const char* footTxt = g_winterView
            ? "Applies live via Proper Shaders (no restart) | /snow  /mods"
            : "All mod commands & hotkeys | /commands  /snow  /mods";
        g_pSmallFont->DrawTextA(nullptr, footTxt, -1, &rcFoot, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP, COL_MUTED);
    }

    ModuriNav::DrawResizeGripAndTooltip(pDevice, g_pFont, winX, winY, winW, winH, resizeHover, s_resizingEdge, hoveredRailTip, rx + railW + 8.0f * uiScale, hoveredRailTipCy, uiScale);

    // =========================================================================
    // 5. Toast Notification (Bottom of Screen, Centered, Auto-Sized)
    // =========================================================================
    if (!g_toastText.empty() && (GetTickCount() - g_toastTick < 1000))
    {
        RECT rcCalc = { 0, 0, 0, 0 };
        if (g_pSmallFont)
            g_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcCalc, DT_CALCRECT | DT_SINGLELINE, 0);

        const float textW = static_cast<float>(rcCalc.right - rcCalc.left);
        const float minW  = 120.0f * uiScale;
        const float toastW = (std::max)(minW, textW + 36.0f * uiScale);
        const float toastH = 34.0f * uiScale;
        const float toastX = (screenW - toastW) * 0.5f;
        const float toastY = screenH - 60.0f * uiScale;

        DrawUtils::DrawRoundedRect(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, COL_BTN_H);
        DrawUtils::DrawRoundedBorder(pDevice, toastX, toastY, toastW, toastH, 4.0f * uiScale, 1.0f * uiScale, COL_PURPLE);

        RECT rcToast = { static_cast<LONG>(toastX), static_cast<LONG>(toastY), static_cast<LONG>(toastX + toastW), static_cast<LONG>(toastY + toastH) };
        if (g_pSmallFont)
            g_pSmallFont->DrawTextA(nullptr, g_toastText.c_str(), -1, &rcToast, DT_CENTER | DT_VCENTER | DT_SINGLELINE, COL_TEXT);
    }

    // Custom Vector Cursor on Top
    DrawUtils::DrawCursor(pDevice, mouseX, mouseY, uiScale);

    cleanupAndExit();
}
