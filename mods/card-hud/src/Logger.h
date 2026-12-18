#pragma once
#include <cstdio>
#include <cstdarg>
#include <windows.h>

inline void Log(const char* fmt, ...)
{
#ifdef _DEBUG
    char buf[512];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);
    OutputDebugStringA(buf);
#else
    (void)fmt;
#endif
}
