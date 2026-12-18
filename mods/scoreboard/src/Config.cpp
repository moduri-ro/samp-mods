#define _CRT_SECURE_NO_WARNINGS
#include "Config.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace ScoreboardCfg
{
    ScoreboardConfig g_cfg;
    static char s_iniPath[MAX_PATH] = { 0 };

    void InitPath(HMODULE hSelf)
    {
        if (GetModuleFileNameA(hSelf, s_iniPath, MAX_PATH) == 0)
        {
            std::snprintf(s_iniPath, MAX_PATH, "Scoreboard.ini");
            return;
        }
        char* dot = std::strrchr(s_iniPath, '.');
        if (dot)
            std::snprintf(dot, MAX_PATH - (dot - s_iniPath), ".ini");
        else
            std::strncat(s_iniPath, ".ini", MAX_PATH - std::strlen(s_iniPath) - 1);
    }

    const char* GetIniPath()
    {
        return s_iniPath;
    }

    void ResetDefaults()
    {
        g_cfg = ScoreboardConfig{};
    }

    void Load()
    {
        if (!s_iniPath[0]) return;
        const char* sec = "Settings";
        g_cfg.enabled = GetPrivateProfileIntA(sec, "enabled", 1, s_iniPath) != 0;
        g_cfg.showFps = GetPrivateProfileIntA(sec, "showFps", 1, s_iniPath) != 0;

        char sortBuf[32] = {};
        GetPrivateProfileStringA(sec, "sort", "id", sortBuf, sizeof(sortBuf), s_iniPath);
        g_cfg.sort = (_stricmp(sortBuf, "score") == 0 || std::strcmp(sortBuf, "1") == 0) ? 1 : 0;

        char colBuf[32] = {};
        GetPrivateProfileStringA(sec, "playerColor", "text", colBuf, sizeof(colBuf), s_iniPath);
        if (_stricmp(colBuf, "dot") == 0 || std::strcmp(colBuf, "0") == 0)
            g_cfg.playerColor = 0;
        else if (_stricmp(colBuf, "none") == 0 || std::strcmp(colBuf, "2") == 0)
            g_cfg.playerColor = 2;
        else
            g_cfg.playerColor = 1;

        g_cfg.maxRows = (std::clamp)(static_cast<int>(GetPrivateProfileIntA(sec, "maxRows", 14, s_iniPath)), 8, 22);

        char fBuf[32] = {};
        GetPrivateProfileStringA(sec, "scale", "1.00", fBuf, sizeof(fBuf), s_iniPath);
        g_cfg.scale = (std::clamp)(static_cast<float>(std::atof(fBuf)), 0.75f, 1.40f);

        GetPrivateProfileStringA(sec, "opacity", "0.90", fBuf, sizeof(fBuf), s_iniPath);
        g_cfg.opacity = (std::clamp)(static_cast<float>(std::atof(fBuf)), 0.50f, 1.00f);
    }

    void Save()
    {
        if (!s_iniPath[0]) return;
        const char* sec = "Settings";
        WritePrivateProfileStringA(sec, "enabled", g_cfg.enabled ? "1" : "0", s_iniPath);
        WritePrivateProfileStringA(sec, "showFps", g_cfg.showFps ? "1" : "0", s_iniPath);
        WritePrivateProfileStringA(sec, "sort", g_cfg.sort == 1 ? "score" : "id", s_iniPath);

        const char* colStr = (g_cfg.playerColor == 1) ? "text" : (g_cfg.playerColor == 2 ? "none" : "dot");
        WritePrivateProfileStringA(sec, "playerColor", colStr, s_iniPath);

        char buf[32];
        std::snprintf(buf, sizeof(buf), "%d", g_cfg.maxRows);
        WritePrivateProfileStringA(sec, "maxRows", buf, s_iniPath);

        std::snprintf(buf, sizeof(buf), "%.2f", g_cfg.scale);
        WritePrivateProfileStringA(sec, "scale", buf, s_iniPath);

        std::snprintf(buf, sizeof(buf), "%.2f", g_cfg.opacity);
        WritePrivateProfileStringA(sec, "opacity", buf, s_iniPath);
    }
}
