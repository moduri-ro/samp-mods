#pragma once
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cwchar>

// One current-session status line beside the ASI. No player names or paths.
namespace MapStatus {
inline const wchar_t* file = nullptr;
inline const char* stage = "init";
inline const char* asset = "pending";
inline bool fullMap=false;
inline int setting = 0, style = -1, tiles = -1;
inline unsigned long error = 0;
inline void Save() {
    if (!file) return;
    HMODULE mod = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&file), &mod)) return;
    wchar_t path[1024]{};
    DWORD len = GetModuleFileNameW(mod, path, 1024);
    if (!len || len >= 1024) return;
    auto leaf = wcsrchr(path, L'\\');
    if (!leaf || wcslen(file) >= size_t(path + 1024 - ++leaf)) return;
    wcscpy_s(leaf, path + 1024 - leaf, file);
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char line[256];
    int n = snprintf(line, sizeof(line),
        "%04u-%02u-%02u %02u:%02u %s stage=%s %s=%d style=%d asset=%s tiles=%d hr=%08lX\r\n",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,fullMap ? "MapaPeM" : "Minimap",
        stage,fullMap ? "key" : "enabled",setting,style,asset,tiles,error);
    if (n <= 0 || n >= int(sizeof(line))) return;
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(h,line,n,&written,nullptr);
    CloseHandle(h);
}
inline void Start(bool map, int value) {
    file = map ? L"MapaPeM.log" : L"DefinitiveMinimap.log";
    setting = value;
    fullMap=map;
    stage="init"; asset="pending"; tiles=style=-1; error=0;
    Save();
}
inline void Stage(const char* next) {
    if (strcmp(stage,next)==0) return;
    stage=next;
    Save();
}
inline void Asset(const char* result, int id, int count, HRESULT hr=S_OK) {
    if (style==id && tiles==count && error==static_cast<unsigned long>(hr) && !strcmp(asset,result)) return;
    style=id; tiles=count; error=hr; asset=result;
    Save();
}
}
