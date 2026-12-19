#include "SampFixesCommon.h"

// ----------------------------------------------------------------------------
// Multiprocess Support (GTA Single-Instance Bypass + ModLoader Per-Process Names)
// ----------------------------------------------------------------------------
static void* g_origCreateFileMappingA = nullptr;
static void* g_origCreateFileMappingW = nullptr;
static void* g_origOpenFileMappingA   = nullptr;
static void* g_origOpenFileMappingW   = nullptr;
static void* g_origCreateSemaphoreA   = nullptr;
static void* g_origCreateSemaphoreW   = nullptr;
static void* g_origOpenSemaphoreA     = nullptr;
static void* g_origOpenSemaphoreW     = nullptr;

static const char* RewriteSharedNameA(const char* name, char (&buf)[32])
{
    if (!name) return nullptr;
    if (strcmp(name, "GTA_PLUGIN_SDK") == 0)
    {
        snprintf(buf, sizeof(buf), "MLSDK_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    if (strcmp(name, "BankLoaderSem") == 0)
    {
        snprintf(buf, sizeof(buf), "BankLoaderSem_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    return name;
}

static const wchar_t* RewriteSharedNameW(const wchar_t* name, wchar_t (&buf)[32])
{
    if (!name) return nullptr;
    if (wcscmp(name, L"GTA_PLUGIN_SDK") == 0)
    {
        swprintf(buf, 32, L"MLSDK_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    if (wcscmp(name, L"BankLoaderSem") == 0)
    {
        swprintf(buf, 32, L"BankLoaderSem_%08X", static_cast<unsigned>(GetCurrentProcessId()));
        return buf;
    }
    return name;
}

static HANDLE WINAPI Hook_CreateFileMappingA(HANDLE hFile, LPSECURITY_ATTRIBUTES lpAttr, DWORD flProtect, DWORD dwMaxHi, DWORD dwMaxLo, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCSTR);
    return reinterpret_cast<Fn>(g_origCreateFileMappingA)(hFile, lpAttr, flProtect, dwMaxHi, dwMaxLo, mapped);
}

static HANDLE WINAPI Hook_CreateFileMappingW(HANDLE hFile, LPSECURITY_ATTRIBUTES lpAttr, DWORD flProtect, DWORD dwMaxHi, DWORD dwMaxLo, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(HANDLE, LPSECURITY_ATTRIBUTES, DWORD, DWORD, DWORD, LPCWSTR);
    return reinterpret_cast<Fn>(g_origCreateFileMappingW)(hFile, lpAttr, flProtect, dwMaxHi, dwMaxLo, mapped);
}

static HANDLE WINAPI Hook_OpenFileMappingA(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCSTR);
    return reinterpret_cast<Fn>(g_origOpenFileMappingA)(dwDesiredAccess, bInheritHandle, mapped);
}

static HANDLE WINAPI Hook_OpenFileMappingW(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCWSTR);
    return reinterpret_cast<Fn>(g_origOpenFileMappingW)(dwDesiredAccess, bInheritHandle, mapped);
}

static HANDLE WINAPI Hook_CreateSemaphoreA(LPSECURITY_ATTRIBUTES lpAttr, LONG lInit, LONG lMax, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCSTR);
    return reinterpret_cast<Fn>(g_origCreateSemaphoreA)(lpAttr, lInit, lMax, mapped);
}

static HANDLE WINAPI Hook_CreateSemaphoreW(LPSECURITY_ATTRIBUTES lpAttr, LONG lInit, LONG lMax, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCWSTR);
    return reinterpret_cast<Fn>(g_origCreateSemaphoreW)(lpAttr, lInit, lMax, mapped);
}

static HANDLE WINAPI Hook_OpenSemaphoreA(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCSTR lpName)
{
    char buf[32];
    const char* mapped = RewriteSharedNameA(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCSTR);
    return reinterpret_cast<Fn>(g_origOpenSemaphoreA)(dwDesiredAccess, bInheritHandle, mapped);
}

static HANDLE WINAPI Hook_OpenSemaphoreW(DWORD dwDesiredAccess, BOOL bInheritHandle, LPCWSTR lpName)
{
    wchar_t buf[32];
    const wchar_t* mapped = RewriteSharedNameW(lpName, buf);
    using Fn = HANDLE(WINAPI*)(DWORD, BOOL, LPCWSTR);
    return reinterpret_cast<Fn>(g_origOpenSemaphoreW)(dwDesiredAccess, bInheritHandle, mapped);
}

static void* g_origFreeLibrary        = nullptr;

static BOOL WINAPI Hook_FreeLibrary(HMODULE hLibModule)
{
    if (!g_bShuttingDown && hLibModule)
    {
        char modPath[MAX_PATH] = {};
        if (GetModuleFileNameA(hLibModule, modPath, MAX_PATH))
        {
            const char* slash = strrchr(modPath, '\\');
            const char* base = slash ? (slash + 1) : modPath;
            const bool isProxy = (_stricmp(base, "ProperShaders.asi") == 0 ||
                                  _stricmp(base, "Borderless.asi") == 0 ||
                                  _stricmp(base, "CardHUD.asi") == 0);
            if (isProxy || _stricmp(base, "std.asi.dll") == 0)
            {
                if (g_bEnableLog)
                {
                    char callerStr[160] = {};
                    FormatAddrModule(_ReturnAddress(), callerStr, sizeof(callerStr));
                    char logPath[MAX_PATH] = {};
                    BuildGtaRootFilePath("moduri_unload.log", logPath, sizeof(logPath));
                    if (FILE* f = fopen(logPath, "a"))
                    {
                        SYSTEMTIME st = {};
                        GetLocalTime(&st);
                        fprintf(f, "%02u:%02u:%02u FreeLibrary(%s) tid=%lu caller=%s\n",
                            st.wHour, st.wMinute, st.wSecond, base,
                            static_cast<unsigned long>(GetCurrentThreadId()), callerStr);
                        fclose(f);
                    }
                }
                if (isProxy)
                    PinModuleSafe(hLibModule);
            }
        }
    }

    using Fn = BOOL(WINAPI*)(HMODULE);
    return reinterpret_cast<Fn>(g_origFreeLibrary)(hLibModule);
}

static void HookKernel32Export(HMODULE hK32, const char* procName, void* detour, void** outTramp)
{
    if (!hK32 || *outTramp) return;
    void* fn = reinterpret_cast<void*>(GetProcAddress(hK32, procName));
    if (!fn) return;
    // Strictly validate known-safe x86 kernel32 prologues before hooking; if an AV/overlay
    // patched the function with an unrecognized stub, skip it cleanly instead of risking a crash.
    const uint8_t* p = reinterpret_cast<const uint8_t*>(fn);
    size_t copyLen = 0;
    if (p[0] == 0x8B && p[1] == 0xFF && p[2] == 0x55 && p[3] == 0x8B && p[4] == 0xEC)
        copyLen = 5; // mov edi, edi; push ebp; mov ebp, esp
    else if (p[0] == 0xFF && p[1] == 0x25)
        copyLen = 6; // jmp dword ptr [imm32] (WOW64 -> kernelbase)
    else if (p[0] == 0xE9)
        copyLen = 5; // existing rel32 jmp (chained safely by InstallJumpHook)
    else
        return;
    InstallJumpHook(fn, detour, outTramp, copyLen);
}

void InstallMultiprocessFixEarly()
{
    if (!g_bEnableMultiprocess)
        return;

    // 1. Bypass GTA SA's single-instance check in WinMain (0x00748734: jne 00748745)
    static const uint8_t kSingleInstJne[2] = { 0x75, 0x0F };
    static const uint8_t kNop2[2]          = { 0x90, 0x90 };
    PatchBytesChecked(0x00748734, kSingleInstJne, kNop2, 2);

    // 2. Patch "GTA_PLUGIN_SDK" literal in stock modloader.asi if loaded
    HMODULE hML = GetModuleHandleA("modloader.asi");
    if (hML)
    {
        const uint8_t* found = FindBytesInModule(hML, reinterpret_cast<const uint8_t*>("GTA_PLUGIN_SDK"), 15);
        if (found)
        {
            char uniqueName[16] = {};
            snprintf(uniqueName, sizeof(uniqueName), "MLSDK_%08X", static_cast<unsigned>(GetCurrentProcessId()));
            PatchBytesChecked(reinterpret_cast<uintptr_t>(found), nullptr, reinterpret_cast<const uint8_t*>(uniqueName), 15);
        }
    }

    // 3. Hook kernel32 named-object APIs so std.bank.dll ("BankLoaderSem") & stock modloader.asi
    //    ("GTA_PLUGIN_SDK") isolate per-process without colliding across 2+ GTA SA windows.
    HMODULE hK32 = GetModuleHandleA("kernel32.dll");
    if (hK32)
    {
        HookKernel32Export(hK32, "CreateFileMappingA", &Hook_CreateFileMappingA, &g_origCreateFileMappingA);
        HookKernel32Export(hK32, "CreateFileMappingW", &Hook_CreateFileMappingW, &g_origCreateFileMappingW);
        HookKernel32Export(hK32, "OpenFileMappingA",   &Hook_OpenFileMappingA,   &g_origOpenFileMappingA);
        HookKernel32Export(hK32, "OpenFileMappingW",   &Hook_OpenFileMappingW,   &g_origOpenFileMappingW);
        HookKernel32Export(hK32, "CreateSemaphoreA",   &Hook_CreateSemaphoreA,   &g_origCreateSemaphoreA);
        HookKernel32Export(hK32, "CreateSemaphoreW",   &Hook_CreateSemaphoreW,   &g_origCreateSemaphoreW);
        HookKernel32Export(hK32, "OpenSemaphoreA",     &Hook_OpenSemaphoreA,     &g_origOpenSemaphoreA);
        HookKernel32Export(hK32, "OpenSemaphoreW",     &Hook_OpenSemaphoreW,     &g_origOpenSemaphoreW);
    }
}

// ----------------------------------------------------------------------------
// Standalone Wind Farm IDE/COL Auto-Loader (0x005B927D pre-CStreaming::Init2)
// Allows removing full-file Mapping\LAe2.ide / LAe2.ipl overrides while keeping
// modloader\Texturi\Wind Farm\windfarm.ide (3209..3212) + windfarm.col active.
// ----------------------------------------------------------------------------
static void* g_origStreamingInit2 = nullptr;

static bool TryGetModelInfoByName(const char* name, int* outId)
{
    typedef void* (__cdecl* GetModelInfoFn)(const char*, int*);
    int id = -1;
    void* mi = reinterpret_cast<GetModelInfoFn>(0x004C5940)(name, &id);
    if (outId) *outId = id;
    return mi != nullptr;
}

static void EnsureWindFarmIdeLoaded()
{
    static bool s_done = false;
    if (s_done)
        return;
    s_done = true;

    int existingId = -1;
    if (TryGetModelInfoByName("windturb_base", &existingId))
        return; // Already registered via LAe2.ide or gta.dat

    char exeDir[MAX_PATH] = {};
    if (!GetModuleFileNameA(nullptr, exeDir, MAX_PATH))
        return;
    if (char* sl = strrchr(exeDir, '\\'))
        *sl = '\0';

    const char* kRelDirs[] = {
        "modloader\\Texturi\\Wind Farm",
        "modloader\\Wind Farm"
    };
    for (const char* relDir : kRelDirs)
    {
        char idePath[MAX_PATH] = {};
        snprintf(idePath, sizeof(idePath), "%s\\%s\\windfarm.ide", exeDir, relDir);
        if (GetFileAttributesA(idePath) == INVALID_FILE_ATTRIBUTES)
            continue;

        typedef void(__cdecl* LoadObjectTypesFn)(const char*);
        reinterpret_cast<LoadObjectTypesFn>(0x005B8400)(idePath);

        if (TryGetModelInfoByName("windturb_base", &existingId))
        {
            Log("[SampFixes] Registered standalone Wind Farm IDE (%s, baseId=%d).\n", idePath, existingId);
            char colPath[MAX_PATH] = {};
            snprintf(colPath, sizeof(colPath), "%s\\%s\\windfarm.col", exeDir, relDir);
            if (GetFileAttributesA(colPath) != INVALID_FILE_ATTRIBUTES)
            {
                typedef void(__cdecl* LoadCollisionFileFn)(const char*, uint8_t);
                reinterpret_cast<LoadCollisionFileFn>(0x005B4E60)(colPath, 0);
                Log("[SampFixes] Loaded standalone Wind Farm COL (%s).\n", colPath);
            }
            return;
        }
    }
}

static void __cdecl Hook_PreStreamingInit2()
{
    EnsureWindFarmIdeLoaded();
    if (g_origStreamingInit2)
        reinterpret_cast<void(__cdecl*)()>(g_origStreamingInit2)();
    else
        reinterpret_cast<void(__cdecl*)()>(0x005B8AD0)();
}

void InstallWindFarmIdeHookEarly()
{
    uint8_t* pCall = reinterpret_cast<uint8_t*>(0x005B927D);
    DWORD oldProt = 0;
    if (VirtualProtect(pCall, 5, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        if (pCall[0] == 0xE8)
        {
            int32_t oldDisp = *reinterpret_cast<int32_t*>(pCall + 1);
            g_origStreamingInit2 = pCall + 5 + oldDisp;
            *reinterpret_cast<int32_t*>(pCall + 1) = static_cast<int32_t>(
                reinterpret_cast<uint8_t*>(&Hook_PreStreamingInit2) - (pCall + 5));
            FlushInstructionCache(GetCurrentProcess(), pCall, 5);
        }
        VirtualProtect(pCall, 5, oldProt, &oldProt);
    }
}


void InstallFreeLibraryGuardEarly()
{
    if (HMODULE hK32 = GetModuleHandleA("kernel32.dll"))
        HookKernel32Export(hK32, "FreeLibrary", &Hook_FreeLibrary, &g_origFreeLibrary);
}

// ----------------------------------------------------------------------------
// SA-MP Font Resource Cleanup on /q (Cooperative with fast.asi)
// ----------------------------------------------------------------------------
// Releases SA-MP's global GDI registrations of gtaweap3.ttf and sampaux3.ttf
// when exiting via /q so Windows does not keep file locks on the game folder.
// Cooperates cleanly with fast.asi via a process-scoped named kernel event:
//   - If fast.asi is loaded, fast.asi owns the /q hook and font release.
//   - If SampFixes.asi runs standalone (no fast.asi), it hooks SA-MP's /q
//     GetTickCount site across R1..R5 & 0.3.DL-R1, releases the fonts once,
//     and chains back to GetTickCount() for normal SA-MP shutdown.
//   - Even if both mods somehow invoke cleanup, the named event guarantees
//     RemoveFontResourceW runs at most once per process (and never if another
//     gta_sa.exe instance is still running).
// ----------------------------------------------------------------------------
static bool IsOnlyGameProcessForFonts()
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;

    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    bool alone = false;
    if (Process32FirstW(snapshot, &entry))
    {
        do {
            if (entry.th32ProcessID != GetCurrentProcessId() &&
                (!_wcsicmp(entry.szExeFile, L"gta_sa.exe") ||
                 !_wcsicmp(entry.szExeFile, L"gta-sa.exe")))
            {
                CloseHandle(snapshot);
                return false;
            }
        } while (Process32NextW(snapshot, &entry));
        alone = (GetLastError() == ERROR_NO_MORE_FILES);
    }
    CloseHandle(snapshot);
    return alone;
}

static bool ClaimSampFontCleanupOnce()
{
    char evtName[64];
    snprintf(evtName, sizeof(evtName), "Local\\ModuriSampFonts_%lu", GetCurrentProcessId());
    HANDLE hEvt = CreateEventA(nullptr, TRUE, TRUE, evtName);
    if (!hEvt)
        return true;
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(hEvt);
        return false;
    }
    return true;
}

static void ReleaseSampFontsOnce()
{
    if (!ClaimSampFontCleanupOnce())
        return;

    wchar_t path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!len || len >= MAX_PATH)
        return;

    wchar_t* name = wcsrchr(path, L'\\');
    if (!name || _wcsicmp(++name, L"gta_sa.exe") != 0)
        return;

    if (!IsOnlyGameProcessForFonts())
    {
        Log("[SampFixes] /q font cleanup skipped: multiple gta_sa.exe instances active.\n");
        return;
    }

    const wchar_t* fonts[] = { L"gtaweap3.ttf", L"sampaux3.ttf" };
    for (const wchar_t* font : fonts)
    {
        if (wcslen(font) >= static_cast<size_t>(path + MAX_PATH - name))
            continue;
        wcscpy(name, font);
        DWORD attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES ||
            (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        BOOL released = RemoveFontResourceW(path);
        Log("[SampFixes] /q font cleanup %ls: %s.\n",
            font, released ? "released one registration" : "no registration released");
    }
}

static uint32_t g_dwQuitFontIndirectTarget = 0;

static DWORD WINAPI Hook_SampQuitGetTickCount()
{
    __try { ReleaseSampFontsOnce(); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    return GetTickCount();
}

void InstallSampQuitFontCleanup(HMODULE hSamp)
{
    if (!hSamp)
        return;

    // If fast.asi is loaded, let fast.asi own the /q FastExit hook + font cleanup cleanly
    // without patching the same call site twice.
    if (GetModuleHandleA("fast.asi") != nullptr)
    {
        Log("[SampFixes] /q font cleanup delegated to fast.asi (co-installed).\n");
        return;
    }

    const uintptr_t dwSamp = reinterpret_cast<uintptr_t>(hSamp);
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(dwSamp);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return;
    const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(dwSamp + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return;

    const DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
    struct SampQuitRva { DWORD ep; const char* name; uint32_t rva; };
    static const SampQuitRva kQuitRvas[] = {
        { 0x031DF13u, "0.3.7-R1",   0x000B28DEu },
        { 0x00CC490u, "0.3.7-R3",   0x000C46EBu },
        { 0x00CC4D0u, "0.3.7-R3-1", 0x000C472Bu },
        { 0x00CBCB0u, "0.3.7-R4",   0x000C3EBBu },
        { 0x00CBCD0u, "0.3.7-R4-2", 0x000C3EEAu },
        { 0x00CBC90u, "0.3.7-R5-1", 0x000C3EAAu },
        { 0x00FDB60u, "0.3.DL-R1",  0x000C557Bu },
    };

    uint32_t targetRva = 0;
    const char* verName = nullptr;
    for (const auto& entry : kQuitRvas)
    {
        if (entry.ep == ep)
        {
            targetRva = entry.rva;
            verName = entry.name;
            break;
        }
    }
    if (!targetRva)
        return;

    uint8_t* callSite = reinterpret_cast<uint8_t*>(dwSamp + targetRva);
    DWORD oldProt = 0;
    if (!VirtualProtect(callSite, 6, PAGE_EXECUTE_READWRITE, &oldProt))
        return;

    bool patched = false;
    if (callSite[0] == 0xE8)
    {
        const int32_t rel = static_cast<int32_t>(
            reinterpret_cast<uintptr_t>(&Hook_SampQuitGetTickCount) - (reinterpret_cast<uintptr_t>(callSite) + 5));
        *reinterpret_cast<int32_t*>(callSite + 1) = rel;
        FlushInstructionCache(GetCurrentProcess(), callSite, 5);
        patched = true;
    }
    else if (callSite[0] == 0xFF && callSite[1] == 0x15)
    {
        g_dwQuitFontIndirectTarget = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Hook_SampQuitGetTickCount));
        *reinterpret_cast<uint32_t*>(callSite + 2) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_dwQuitFontIndirectTarget));
        FlushInstructionCache(GetCurrentProcess(), callSite, 6);
        patched = true;
    }

    VirtualProtect(callSite, 6, oldProt, &oldProt);
    if (patched)
        Log("[SampFixes] Installed standalone SA-MP %s /q font cleanup hook at samp.dll+0x%08X.\n", verName, targetRva);
}
