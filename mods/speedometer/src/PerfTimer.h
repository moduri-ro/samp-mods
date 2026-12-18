#pragma once
#include <windows.h>
#include <cstdio>

struct PerfPoint
{
    LARGE_INTEGER start;
};

class PerfScope
{
public:
    PerfScope(const char* /*name*/, double /*thresholdMs*/ = 1.5) {}
    ~PerfScope() {}

    static void LogPerf(const char* /*scopeName*/, double /*elapsedMs*/) {}
    static void LogMessage(const char* /*fmt*/, ...) {}

private:
    const char* m_name;
    double m_thresholdMs;
    LARGE_INTEGER m_freq;
    LARGE_INTEGER m_start;
};

// POD helper functions compatible with functions containing SEH (__try / __except)
inline PerfPoint PerfStart()
{
    PerfPoint p;
    QueryPerformanceCounter(&p.start);
    return p;
}

inline void PerfEnd(const char* name, PerfPoint p, double thresholdMs = 1.5)
{
    LARGE_INTEGER end, freq;
    QueryPerformanceCounter(&end);
    QueryPerformanceFrequency(&freq);
    double elapsedMs = (static_cast<double>(end.QuadPart - p.start.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart);
    if (elapsedMs >= thresholdMs)
    {
        PerfScope::LogPerf(name, elapsedMs);
    }
}
