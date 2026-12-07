#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <string>
#include "Config.h"

namespace PerfLog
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
        uint64_t borderLight = 0;
        uint64_t sheen = 0;
        uint64_t shapes = 0;
        uint64_t texRects = 0;
        uint64_t textSubmit = 0;
        uint64_t textFlush = 0;
        uint64_t updateFn = 0;
        uint64_t menuFn = 0;
        uint64_t tdHook = 0;

        uint64_t tdCalls = 0;
        uint64_t glyphHits = 0;
        uint64_t glyphMisses = 0;
        uint64_t flushCount = 0;
        uint64_t shapeDIPs = 0;
        uint64_t texDIPs = 0;
        uint64_t borderQuads = 0;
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
        std::string p = Config::GetIniPath();
        size_t pos = p.find_last_of("\\/");
        if (pos != std::string::npos)
            return p.substr(0, pos + 1) + "CardHUD_perf.log";
        return "CardHUD_perf.log";
    }

    inline void RefreshEnabled()
    {
        const bool newEnabled = (GetPrivateProfileIntA("Settings", "PerfLog", 0, Config::GetIniPath().c_str()) != 0);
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

        if (s_lastIniCheckTick == 0)
        {
            s_lastIniCheckTick = 1;
            RefreshEnabled();
        }

        if (!s_enabled)
            return;

        const DWORD nowTick = GetTickCount();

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

        const double rTot  = toUs(g_acc.renderTotal);
        const double capUs = toUs(g_acc.captureSB);
        const double appUs = toUs(g_acc.applySB);
        const double brdUs = toUs(g_acc.borderLight);
        const double shnUs = toUs(g_acc.sheen);
        const double shpUs = toUs(g_acc.shapes);
        const double texUs = toUs(g_acc.texRects);
        const double txtUs = toUs(g_acc.textSubmit);
        const double flsUs = toUs(g_acc.textFlush);
        const double updUs = toUs(g_acc.updateFn);
        const double mnuUs = toUs(g_acc.menuFn);
        const double tdUs  = toUs(g_acc.tdHook);
        const double otherUs = rTot - (capUs + appUs + brdUs + shnUs + shpUs + texUs + txtUs + flsUs);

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
                fprintf(f, "# CardHUD Performance Profiler Log (units: microseconds per frame unless noted)\n");
            }
            fprintf(f,
                "[%02u:%02u:%02u] fps=%.1f frame=%.2fms | render=%.0fus (capSB=%.0f applySB=%.0f border=%.0f(q=%.0f) sheen=%.0f shapes=%.0f tex=%.0f textSub=%.0f textFlush=%.0f other=%.0f) | upd=%.0fus menu=%.0fus tdHook=%.0fus(%.1f/f) | glyph=%.1f/%.1f flush=%.1f shapeDIP=%.1f texDIP=%.1f\n",
                st.wHour, st.wMinute, st.wSecond,
                fps, frameMs,
                rTot, capUs, appUs, brdUs, static_cast<double>(g_acc.borderQuads) * invFrames,
                shnUs, shpUs, texUs, txtUs, flsUs, otherUs,
                updUs, mnuUs, tdUs, static_cast<double>(g_acc.tdCalls) * invFrames,
                static_cast<double>(g_acc.glyphHits) * invFrames,
                static_cast<double>(g_acc.glyphMisses) * invFrames,
                static_cast<double>(g_acc.flushCount) * invFrames,
                static_cast<double>(g_acc.shapeDIPs) * invFrames,
                static_cast<double>(g_acc.texDIPs) * invFrames);
            fclose(f);
        }

        g_acc = Accum{};
    }
}
