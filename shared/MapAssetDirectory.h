#pragma once
#include <Windows.h>
#include <string>

namespace MapAssetDirectory {
// GTA's TXD loader needs a narrow path. Reject lossy conversions, including
// best-fit mappings that could silently select a different directory.
inline std::string Exact(const std::wstring& path) {
    char bytes[MAX_PATH]{};
    wchar_t check[MAX_PATH]{};
    if (!WideCharToMultiByte(CP_ACP,0,path.c_str(),-1,bytes,MAX_PATH,nullptr,nullptr) ||
        !MultiByteToWideChar(CP_ACP,0,bytes,-1,check,MAX_PATH) || path!=check) return {};
    return bytes;
}
inline std::string Resolve(const std::wstring& dir) {
    auto normal=Exact(dir);
    if (!normal.empty() && normal.size()<MAX_PATH-48) return normal;
    wchar_t buf[MAX_PATH]{};
    DWORD n=GetShortPathNameW(dir.c_str(),buf,MAX_PATH);
    if (n && n<MAX_PATH) {
        auto alias=Exact(buf);
        if (!alias.empty() && alias.size()<MAX_PATH-48) return alias;
    }
    // Volumes with 8.3 names disabled can still use the game's working directory.
    n=GetCurrentDirectoryW(MAX_PATH,buf);
    if (n && n<MAX_PATH) {
        std::wstring cwd(buf);
        if (cwd.back()!=L'\\') cwd+=L'\\';
        if (dir.size()>=cwd.size() && !_wcsnicmp(dir.c_str(),cwd.c_str(),cwd.size())) {
            auto relative=Exact(L".\\"+dir.substr(cwd.size()));
            if (relative.size()<MAX_PATH-48) return relative;
        }
    }
    return {};
}
inline std::string ForModule(HMODULE module) {
    wchar_t path[1024]{};
    DWORD n=GetModuleFileNameW(module,path,1024);
    if (!n || n>=1024) return {};
    std::wstring full(path,n);
    return Resolve(full.substr(0,full.find_last_of(L'\\')+1));
}
}
