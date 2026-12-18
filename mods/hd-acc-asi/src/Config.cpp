#include "Config.h"
#include <cstdio>
#include <cstring>

namespace
{
    HMODULE g_hModule           = nullptr;
    char g_moduleDir[MAX_PATH]  = {};
    char g_iniPath[MAX_PATH]    = {};
    char g_posIniPath[MAX_PATH] = {};

    bool g_enableParrot   = true;
    bool g_parrotWingAnim = true;
    bool g_parrotEyeBlink = true;
    bool g_enableSantaHat = true;
    bool g_enableXmasTree = true;
    bool g_enableSnowmen  = true;
    bool g_enableLog      = false;

    void InitPaths()
    {
        if (g_iniPath[0] != '\0')
            return;

        HMODULE hSelf = g_hModule;
        if (!hSelf)
        {
            GetModuleHandleExA(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCSTR>(&InitPaths),
                &hSelf);
        }

        char path[MAX_PATH] = {};
        if (GetModuleFileNameA(hSelf, path, MAX_PATH))
        {
            char* slash = strrchr(path, '\\');
            if (slash)
            {
                size_t dirLen = static_cast<size_t>(slash - path);
                if (dirLen < sizeof(g_moduleDir))
                {
                    memcpy(g_moduleDir, path, dirLen);
                    g_moduleDir[dirLen] = '\0';
                }
            }
        }
        if (g_moduleDir[0] == '\0')
            strcpy_s(g_moduleDir, ".");

        snprintf(g_iniPath, sizeof(g_iniPath), "%s\\HDacc.ini", g_moduleDir);
        snprintf(g_posIniPath, sizeof(g_posIniPath), "%s\\acc_positions.ini", g_moduleDir);

        // Seamless migration from older HDPets.ini / pet_positions.ini if present
        if (GetFileAttributesA(g_posIniPath) == INVALID_FILE_ATTRIBUTES)
        {
            char legacyPos[MAX_PATH] = {};
            snprintf(legacyPos, sizeof(legacyPos), "%s\\pet_positions.ini", g_moduleDir);
            if (GetFileAttributesA(legacyPos) != INVALID_FILE_ATTRIBUTES)
                CopyFileA(legacyPos, g_posIniPath, TRUE);
        }
    }
}

namespace Config
{
    void SetModuleHandle(HMODULE hMod)
    {
        if (hMod)
        {
            g_hModule = hMod;
            g_iniPath[0] = '\0';
            InitPaths();
        }
    }

    const char* GetModuleDir()
    {
        InitPaths();
        return g_moduleDir;
    }

    const char* GetIniPath()
    {
        InitPaths();
        return g_iniPath;
    }

    const char* GetPositionsIniPath()
    {
        InitPaths();
        return g_posIniPath;
    }

    void Load()
    {
        InitPaths();
        if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES)
        {
            Save();
            return;
        }

        g_enableParrot   = GetPrivateProfileIntA("Parrot", "EnableParrot", 1, g_iniPath) != 0;
        g_parrotWingAnim = GetPrivateProfileIntA("Parrot", "ParrotWingAnim", 1, g_iniPath) != 0;
        g_parrotEyeBlink = GetPrivateProfileIntA("Parrot", "ParrotEyeBlink", 1, g_iniPath) != 0;
        g_enableSantaHat = GetPrivateProfileIntA("SantaHat", "EnableSantaHat", 1, g_iniPath) != 0;
        g_enableXmasTree = GetPrivateProfileIntA("XmasTree", "EnableXmasTree", 1, g_iniPath) != 0;
        g_enableSnowmen  = GetPrivateProfileIntA("Snowmen", "EnableSnowmen", 1, g_iniPath) != 0;
        g_enableLog      = GetPrivateProfileIntA("Diagnostics", "EnableLog", 0, g_iniPath) != 0;
    }

    void Save()
    {
        InitPaths();
        WritePrivateProfileStringA("Parrot", "EnableParrot", g_enableParrot ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Parrot", "ParrotWingAnim", g_parrotWingAnim ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Parrot", "ParrotEyeBlink", g_parrotEyeBlink ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("SantaHat", "EnableSantaHat", g_enableSantaHat ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("XmasTree", "EnableXmasTree", g_enableXmasTree ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Snowmen", "EnableSnowmen", g_enableSnowmen ? "1" : "0", g_iniPath);
        WritePrivateProfileStringA("Diagnostics", "EnableLog", g_enableLog ? "1" : "0", g_iniPath);
    }

    void ResetToDefaults()
    {
        g_enableParrot   = true;
        g_parrotWingAnim = true;
        g_parrotEyeBlink = true;
        g_enableSantaHat = true;
        g_enableXmasTree = true;
        g_enableSnowmen  = true;
        Save();
    }

    bool GetEnableParrot() { return g_enableParrot; }
    void SetEnableParrot(bool v) { g_enableParrot = v; }

    bool GetParrotWingAnim() { return g_parrotWingAnim; }
    void SetParrotWingAnim(bool v) { g_parrotWingAnim = v; }

    bool GetParrotEyeBlink() { return g_parrotEyeBlink; }
    void SetParrotEyeBlink(bool v) { g_parrotEyeBlink = v; }

    bool GetEnableSantaHat() { return g_enableSantaHat; }
    void SetEnableSantaHat(bool v) { g_enableSantaHat = v; }

    bool GetEnableXmasTree() { return g_enableXmasTree; }
    void SetEnableXmasTree(bool v) { g_enableXmasTree = v; }

    bool GetEnableSnowmen() { return g_enableSnowmen; }
    void SetEnableSnowmen(bool v) { g_enableSnowmen = v; }

    bool GetEnableLog() { return g_enableLog; }
    void SetEnableLog(bool v) { g_enableLog = v; }
}
