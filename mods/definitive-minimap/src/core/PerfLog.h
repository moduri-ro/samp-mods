#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <string>
#include "Config.h"

namespace MinimapPerfLog
{
    inline bool s_enabled = false;
    inline LARGE_INTEGER s_freq = { 0 };
    inline DWORD s_lastReportTick = 0;
    inline DWORD s_lastIniCheckTick = 0;
    inline LARGE_INTEGER s_lastFrameQpc = { 0 };
    inline bool s_fileStarted = false;

    struct Accum
    {
        uint64_t frames = 0;
        uint64_t frameWallTicks = 0;
        uint64_t renderTotal = 0;
        uint64_t captureSB = 0;
        uint64_t applySB = 0;
        uint64_t mapRT = 0;
        uint64_t chunks = 0;
        uint64_t gangZones = 0;
        uint64_t gps = 0;
        uint64_t blipRT = 0;
        uint64_t overlays = 0;
        uint64_t sprites = 0;
        uint64_t cameraUpd = 0;

        uint64_t chunkDraws = 0;
        uint64_t gangZoneDraws = 0;
        uint64_t totalDIPs = 0;
    };
    inline Accum g_acc;

    inline LARGE_INTEGER Now()
    {
        LARGE_INTEGER li{};
        if (s_enabled)
            QueryPerformanceCounter(&li);
        return li;
    }

    inline void AddTicks(uint64_t& bucket, const LARGE_INTEGER& start)
    {
        if (!s_enabled || start.QuadPart == 0)
            return;
        LARGE_INTEGER end{};
        QueryPerformanceCounter(&end);
        if (end.QuadPart >= start.QuadPart)
            bucket += static_cast<uint64_t>(end.QuadPart - start.QuadPart);
    }

    inline std::string GetLogPath()
    {
        std::string p = RadarConfig::GetIniPath();
        size_t pos = p.find_last_of("\\/");
        if (pos != std::string::npos)
            return p.substr(0, pos + 1) + "DefinitiveMinimap_perf.log";
        return "DefinitiveMinimap_perf.log";
    }

    inline void RefreshEnabled()
    {
        const bool newEnabled = (GetPrivateProfileIntA("Settings", "PerfLog", 0, RadarConfig::GetIniPath().c_str()) != 0);
        if (newEnabled != s_enabled)
        {
            s_enabled = newEnabled;
            g_acc = Accum{};
            s_lastReportTick = GetTickCount();
            s_lastFrameQpc.QuadPart = 0;
        }
    }

    inline void TickEndOfFrame()
    {
        if (s_freq.QuadPart == 0)
            QueryPerformanceFrequency(&s_freq);

        const DWORD nowTick = GetTickCount();
        if (s_lastIniCheckTick == 0 || (nowTick - s_lastIniCheckTick) >= 2000)
        {
            s_lastIniCheckTick = nowTick ? nowTick : 1;
            RefreshEnabled();
        }

        if (!s_enabled)
            return;

        LARGE_INTEGER curQpc{};
        QueryPerformanceCounter(&curQpc);
        if (s_lastFrameQpc.QuadPart != 0 && curQpc.QuadPart > s_lastFrameQpc.QuadPart)
        {
            g_acc.frameWallTicks += static_cast<uint64_t>(curQpc.QuadPart - s_lastFrameQpc.QuadPart);
            g_acc.frames++;
        }
        s_lastFrameQpc = curQpc;

        if (s_lastReportTick == 0)
        {
            s_lastReportTick = nowTick;
            return;
        }
        if ((nowTick - s_lastReportTick) < 2000 || g_acc.frames == 0)
            return;
        s_lastReportTick = nowTick;

        const double freq = static_cast<double>(s_freq.QuadPart);
        const double invFrames = 1.0 / static_cast<double>(g_acc.frames);
        const double wallSec = static_cast<double>(g_acc.frameWallTicks) / freq;
        const double fps = (wallSec > 0.0) ? (static_cast<double>(g_acc.frames) / wallSec) : 0.0;
        const double frameMs = (wallSec * 1000.0) * invFrames;

        auto toUs = [&](uint64_t ticks) -> double {
            return (static_cast<double>(ticks) * 1000000.0 / freq) * invFrames;
        };

        SYSTEMTIME st{};
        GetLocalTime(&st);

        std::string logPath = GetLogPath();
        const char* mode = s_fileStarted ? "a" : "w";
        FILE* f = fopen(logPath.c_str(), mode);
        if (f)
        {
            if (!s_fileStarted)
            {
                s_fileStarted = true;
                fprintf(f, "# DefinitiveMinimap Performance Profiler Log (units: microseconds per frame unless noted)\n");
            }
            fprintf(f,
                "[%02u:%02u:%02u] fps=%.1f frame=%.2fms | enabled=%d | render=%.0fus (capSB=%.0f applySB=%.0f cam=%.0f mapRT=%.0f[chunks=%.0f(%.1f) gz=%.0f(%.1f) gps=%.0f] blipRT=%.0f overlay=%.0f sprites=%.0f) | DIPs=%.1f/f\n",
                st.wHour, st.wMinute, st.wSecond,
                fps, frameMs,
                RadarConfig::GetEnabled() ? 1 : 0,
                toUs(g_acc.renderTotal), toUs(g_acc.captureSB), toUs(g_acc.applySB), toUs(g_acc.cameraUpd),
                toUs(g_acc.mapRT), toUs(g_acc.chunks), static_cast<double>(g_acc.chunkDraws) * invFrames,
                toUs(g_acc.gangZones), static_cast<double>(g_acc.gangZoneDraws) * invFrames,
                toUs(g_acc.gps), toUs(g_acc.blipRT), toUs(g_acc.overlays), toUs(g_acc.sprites),
                static_cast<double>(g_acc.totalDIPs) * invFrames);
            fclose(f);
        }

        g_acc = Accum{};
    }
}
