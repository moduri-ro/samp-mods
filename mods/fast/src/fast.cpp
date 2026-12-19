#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <wchar.h>
#pragma comment(lib, "gdi32.lib")
#include <timeapi.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <intrin.h>

#ifndef _MSC_VER
#define _ReturnAddress() __builtin_return_address(0)
#endif

#pragma comment(lib, "winmm.lib")

/*
 * fast.asi v2.4 by moduri.ro
 * Faster SA-MP connection, spawn streaming, and exit.
 * The startup screens retain their rendering and cleanup calls for D3D9 compatibility.
 *
 * Architecture:
 *   1. Windows OS RAM File Cache (SA-MP Addon Method):
 *      - Strips FILE_FLAG_NO_BUFFERING on CreateFileA/W so Windows caches .img archives in RAM
 *   2. SA-MP Spawn Streaming:
 *      - Universal Sleep IAT pump in samp.dll calling CStreaming::Update (0x0040E670)
 *      - Eliminates the 1-2s freeze right after "Connected. Joining the game..."
 *   3. SA-MP Connection Delay:
 *      - Instant connection trigger (.poop1 at dwSamp + 0x2D3C45 and .text at 0x8A3E)
 *      - Connects on Frame 0 immediately without waiting 3000ms
 *   4. FastExit:
 *      - SA-MP /q & /quit instant kernel termination across SA-MP versions (R1..R5, DL)
 */

#pragma comment(linker, "/EXPORT:fast_info=_fast_info@0")

extern "C" __declspec(dllexport) const char* __stdcall fast_info()
{
    return "fast.asi v2.4 by moduri.ro - Fast Connect, Spawn Streaming & FastExit";
}

static char g_logPath[MAX_PATH] = {};

static void InitLogPath(HMODULE hMod)
{
    char path[MAX_PATH] = {};
    if (GetModuleFileNameA(hMod, path, MAX_PATH))
    {
        char* slash = strrchr(path, '\\');
        if (slash)
        {
            slash[1] = '\0';
            snprintf(g_logPath, sizeof(g_logPath), "%sfast.log", path);
            return;
        }
    }
    strcpy_s(g_logPath, "fast.log");
}

static void Log(const char* fmt, ...)
{
    char buf[512];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);
    OutputDebugStringA(buf);

    if (!g_logPath[0])
        return;
    FILE* f = fopen(g_logPath, "a");
    if (f)
    {
        fputs(buf, f);
        fclose(f);
    }
}

// Memory patching helpers
static bool MemPatch(void* pAddress, const void* pData, size_t size)
{
    DWORD oldProtect;
    if (!VirtualProtect(pAddress, size, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    memcpy(pAddress, pData, size);
    FlushInstructionCache(GetCurrentProcess(), pAddress, size);
    VirtualProtect(pAddress, size, oldProtect, &oldProtect);
    return true;
}

static bool MemNop(void* pAddress, size_t size)
{
    DWORD oldProtect;
    if (!VirtualProtect(pAddress, size, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    memset(pAddress, 0x90, size);
    FlushInstructionCache(GetCurrentProcess(), pAddress, size);
    VirtualProtect(pAddress, size, oldProtect, &oldProtect);
    return true;
}

template <typename T>
static bool MemWrite(DWORD dwAddress, T value)
{
    return MemPatch((void*)dwAddress, &value, sizeof(T));
}

static bool CheckByte(DWORD dwAddress, BYTE expected)
{
    DWORD oldProtect;
    if (!VirtualProtect((void*)dwAddress, 1, PAGE_EXECUTE_READ, &oldProtect))
        return false;
    BYTE actual = *(BYTE*)dwAddress;
    VirtualProtect((void*)dwAddress, 1, oldProtect, &oldProtect);
    return (actual == expected);
}

// --------------------------------------------------------------------------
// 2. Windows OS RAM File Cache Enablement (SA-MP Addon Method)
// --------------------------------------------------------------------------
typedef HANDLE (WINAPI *CreateFileA_t)(
    LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile
);

typedef HANDLE (WINAPI *CreateFileW_t)(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile
);

static CreateFileA_t g_OrigCreateFileA = NULL;
static CreateFileW_t g_OrigCreateFileW = NULL;
static const DWORD ADDR_IAT_CREATEFILEA = 0x008580A0;
static const DWORD ADDR_IAT_CREATEFILEW = 0x0085817C;

static HANDLE WINAPI Hooked_CreateFileA(
    LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    if (dwFlagsAndAttributes & FILE_FLAG_NO_BUFFERING)
    {
        dwFlagsAndAttributes &= ~FILE_FLAG_NO_BUFFERING;
    }
    if (g_OrigCreateFileA)
    {
        return g_OrigCreateFileA(lpFileName, dwDesiredAccess, dwShareMode,
            lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    }
    return CreateFileA(lpFileName, dwDesiredAccess, dwShareMode,
        lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}

static HANDLE WINAPI Hooked_CreateFileW(
    LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes, HANDLE hTemplateFile)
{
    if (dwFlagsAndAttributes & FILE_FLAG_NO_BUFFERING)
    {
        dwFlagsAndAttributes &= ~FILE_FLAG_NO_BUFFERING;
    }
    if (g_OrigCreateFileW)
    {
        return g_OrigCreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
            lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    }
    return CreateFileW(lpFileName, dwDesiredAccess, dwShareMode,
        lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}

// --------------------------------------------------------------------------
// 3. SA-MP Zero-Freeze Spawn Streaming Pump (Universal Sleep IAT Hook)
// --------------------------------------------------------------------------
static DWORD g_dwMainThreadId = 0;
static uintptr_t g_dwSampBase = 0;
typedef void (WINAPI *Sleep_t)(DWORD dwMilliseconds);
static Sleep_t g_OrigSampSleep = nullptr;

static void WINAPI Hooked_SampSleep(DWORD dwMilliseconds)
{
    // Only intercept short 1..5ms delays on the main game thread once the game is running (gGameState == 9)
    if (dwMilliseconds >= 1 && dwMilliseconds <= 5 &&
        GetCurrentThreadId() == g_dwMainThreadId &&
        *(DWORD*)0x00C8D4C0 == 9)
    {
        const uint8_t* ret = (const uint8_t*)_ReturnAddress();
        // In all SA-MP versions (R1..R5, DL):
        // - FrameLimiter calls use 6-byte 'call dword ptr [Sleep]' (FF 15 xx xx xx xx) -> must sleep normally!
        // - Model/skin streaming wait loops hoist Sleep into a register and use 2-byte 'call reg' (FF D0..D7)
        if (ret[-2] == 0xFF && (ret[-1] & 0xF8) == 0xD0)
        {
            static bool s_bInStreamingUpdate = false;
            if (!s_bInStreamingUpdate)
            {
                s_bInStreamingUpdate = true;
                typedef void (__cdecl *StreamingUpdate_t)();
                ((StreamingUpdate_t)0x0040E670)();
                s_bInStreamingUpdate = false;
                return;
            }
        }
    }

    if (g_OrigSampSleep)
        g_OrigSampSleep(dwMilliseconds);
    else
        Sleep(dwMilliseconds);
}

static void HookModuleIAT(HMODULE hMod)
{
    if (!hMod) return;
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hMod;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((uintptr_t)hMod + dos->e_lfanew);
    DWORD importRVA = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!importRVA) return;

    PIMAGE_IMPORT_DESCRIPTOR imp = (PIMAGE_IMPORT_DESCRIPTOR)((uintptr_t)hMod + importRVA);
    while (imp->Name)
    {
        const char* modName = (const char*)((uintptr_t)hMod + imp->Name);
        if (_stricmp(modName, "KERNEL32.dll") == 0)
        {
            PIMAGE_THUNK_DATA thunkIAT = (PIMAGE_THUNK_DATA)((uintptr_t)hMod + imp->FirstThunk);
            PIMAGE_THUNK_DATA thunkINT = imp->OriginalFirstThunk ?
                (PIMAGE_THUNK_DATA)((uintptr_t)hMod + imp->OriginalFirstThunk) : thunkIAT;

            while (thunkIAT->u1.Function)
            {
                if (!IMAGE_SNAP_BY_ORDINAL(thunkINT->u1.Ordinal))
                {
                    PIMAGE_IMPORT_BY_NAME importByName = (PIMAGE_IMPORT_BY_NAME)((uintptr_t)hMod + thunkINT->u1.AddressOfData);
                    if (strcmp((const char*)importByName->Name, "Sleep") == 0)
                    {
                        DWORD oldProtect;
                        VirtualProtect(&thunkIAT->u1.Function, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect);
                        if (!g_OrigSampSleep)
                            g_OrigSampSleep = (Sleep_t)thunkIAT->u1.Function;
                        thunkIAT->u1.Function = (uintptr_t)Hooked_SampSleep;
                        VirtualProtect(&thunkIAT->u1.Function, sizeof(void*), oldProtect, &oldProtect);
                        Log("[fast.asi] Installed SA-MP Sleep IAT streaming pump hook dynamically in samp.dll\n");
                    }
                }
                thunkIAT++;
                thunkINT++;
            }
        }
        imp++;
    }
}

static bool InstallSampSleepHook(HMODULE hSamp)
{
    if (!hSamp) return false;
    uintptr_t dwSamp = (uintptr_t)hSamp;
    g_dwSampBase = dwSamp;

    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hSamp;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)(dwSamp + dos->e_lfanew);
    DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;

    HMODULE hKernel = GetModuleHandleA("kernel32.dll");
    FARPROC pKernelSleep = hKernel ? GetProcAddress(hKernel, "Sleep") : nullptr;
    if (!g_OrigSampSleep && pKernelSleep)
    {
        g_OrigSampSleep = (Sleep_t)pKernelSleep;
    }

    bool bHooked = false;

    // 1. Direct inner IAT offset for SA-MP 0.3.7-R1 (0xD323C)
    if (ep == 0x31DF13)
    {
        uintptr_t pSleepIat = dwSamp + 0xD323C;
        DWORD oldProtect;
        if (VirtualProtect((void*)pSleepIat, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
        {
            *(Sleep_t*)pSleepIat = Hooked_SampSleep;
            VirtualProtect((void*)pSleepIat, sizeof(void*), oldProtect, &oldProtect);
            Log("[fast.asi] Installed SA-MP 0.3.7-R1 Sleep inner IAT hook at dwSamp+0xD323C\n");
            bHooked = true;
        }
    }

    // 2. Dynamic scan in .rdata for pointers to Sleep (covers R2 and variations)
    if (pKernelSleep)
    {
        for (DWORD i = 0; i < nt->FileHeader.NumberOfSections; i++)
        {
            PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt) + i;
            if (strncmp((const char*)sec->Name, ".rdata", 6) == 0)
            {
                uintptr_t* pStart = (uintptr_t*)(dwSamp + sec->VirtualAddress);
                uintptr_t* pEnd = (uintptr_t*)(dwSamp + sec->VirtualAddress + sec->Misc.VirtualSize);
                for (uintptr_t* p = pStart; p < pEnd; p++)
                {
                    if (*p == (uintptr_t)pKernelSleep)
                    {
                        DWORD oldProtect;
                        if (VirtualProtect(p, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
                        {
                            *p = (uintptr_t)Hooked_SampSleep;
                            VirtualProtect(p, sizeof(void*), oldProtect, &oldProtect);
                            Log("[fast.asi] Replaced Sleep pointer at samp.dll+0x%X\n", (uintptr_t)p - dwSamp);
                            bHooked = true;
                        }
                    }
                }
            }
        }
    }

    // 3. Standard PE IAT hook (for unpacked versions: R3, R4, R5, DL)
    HookModuleIAT(hSamp);

    return bHooked;
}

static void InstallFileBufferingHooks()
{
    DWORD oldProtect;
    if (VirtualProtect((void*)ADDR_IAT_CREATEFILEA, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        g_OrigCreateFileA = *(CreateFileA_t*)ADDR_IAT_CREATEFILEA;
        *(CreateFileA_t*)ADDR_IAT_CREATEFILEA = Hooked_CreateFileA;
        VirtualProtect((void*)ADDR_IAT_CREATEFILEA, sizeof(void*), oldProtect, &oldProtect);
    }
    if (VirtualProtect((void*)ADDR_IAT_CREATEFILEW, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect))
    {
        g_OrigCreateFileW = *(CreateFileW_t*)ADDR_IAT_CREATEFILEW;
        *(CreateFileW_t*)ADDR_IAT_CREATEFILEW = Hooked_CreateFileW;
        VirtualProtect((void*)ADDR_IAT_CREATEFILEW, sizeof(void*), oldProtect, &oldProtect);
    }
}

// --------------------------------------------------------------------------
// 4. SA-MP Zero-Delay Suite (Immediate Connect on Frame 0)
// --------------------------------------------------------------------------
static bool PatchSampAllDelays(HMODULE hSamp)
{
    if (!hSamp) return false;
    DWORD dwSamp = (DWORD)hSamp;

    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)dwSamp;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)(dwSamp + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;
    DWORD imgSize = nt->OptionalHeader.SizeOfImage;
    bool bPatchedAny = false;

    // SA-MP 0.3.7-R1 (EntryPoint 0x31DF13)
    if (ep == 0x31DF13 && imgSize > 0x2D4000)
    {
        // 1. Initial connection delay timer in .poop1 section (3000ms -> 0ms) + NOP abort jump
        if (CheckByte(dwSamp + 0x2D3C44, 0x3D) && *(int*)(dwSamp + 0x2D3C45) == 3000)
        {
            MemWrite<int>(dwSamp + 0x2D3C45, 0);
            Log("[fast.asi] Patched samp.dll+0x2D3C45 (.poop1 Connect delay): 3000 -> 0\n");
            bPatchedAny = true;
        }
        if (CheckByte(dwSamp + 0x2D3C5C, 0x0F) && CheckByte(dwSamp + 0x2D3C5D, 0x86))
        {
            MemNop((void*)(dwSamp + 0x2D3C5C), 6);
            Log("[fast.asi] Patched samp.dll+0x2D3C5C (NOP JBE .poop1 connect abort jump)\n");
            bPatchedAny = true;
        }

        // 2. Initial connect delay in .text (3000ms -> 0ms) + NOP abort jump
        if (CheckByte(dwSamp + 0x8A3D, 0x3D) && *(int*)(dwSamp + 0x8A3E) == 3000)
        {
            MemWrite<int>(dwSamp + 0x8A3E, 0);
            Log("[fast.asi] Patched samp.dll+0x8A3E (Connect delay): 3000 -> 0\n");
            bPatchedAny = true;
        }
        if (CheckByte(dwSamp + 0x8A42, 0x76))
        {
            MemNop((void*)(dwSamp + 0x8A42), 2);
            Log("[fast.asi] Patched samp.dll+0x8A42 (NOP JBE connect abort jump)\n");
            bPatchedAny = true;
        }

        // 3. Reconnect timeout delay (3000ms -> 0ms)
        if (*(int*)(dwSamp + 0x26DC1) == 3000)
        {
            MemWrite<int>(dwSamp + 0x26DC1, 0);
            Log("[fast.asi] Patched samp.dll+0x26DC1 (Reconnect timeout): 3000 -> 0\n");
            bPatchedAny = true;
        }
    }
    // SA-MP 0.3.7-R3 / R3-1 (EntryPoint 0xCC490 / 0xCC4D0)
    else if ((ep == 0xCC490 || ep == 0xCC4D0) && imgSize > 0x9000)
    {
        if (CheckByte(dwSamp + 0x85E1, 0x3D) && *(int*)(dwSamp + 0x85E2) == 3000)
        {
            MemWrite<int>(dwSamp + 0x85E2, 0);
            Log("[fast.asi] Patched SA-MP R3 Connect delay: 3000 -> 0\n");
            bPatchedAny = true;
        }
    }

    return bPatchedAny;
}

// --------------------------------------------------------------------------
// 5. FastExit Instant Zero-Freeze Exit Suite (Method 2: TerminateProcess)
// --------------------------------------------------------------------------
static bool IsOnlyGameProcess()
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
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
        alone = GetLastError() == ERROR_NO_MORE_FILES;
    }
    CloseHandle(snapshot);
    return alone;
}

static bool ClaimSampFontCleanupOnce()
{
    char evtName[64];
    snprintf(evtName, sizeof(evtName), "Local\\ModuriSampFonts_%lu", GetCurrentProcessId());
    HANDLE hEvt = CreateEventA(nullptr, TRUE, TRUE, evtName);
    if (!hEvt) return true;
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        CloseHandle(hEvt);
        return false;
    }
    return true;
}

static void ReleaseSampFonts()
{
    if (!ClaimSampFontCleanupOnce())
    {
        Log("[fast.asi] Font cleanup skipped: already released by another plugin.\n");
        return;
    }
    wchar_t path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!len || len >= MAX_PATH) return;
    wchar_t* name = wcsrchr(path, L'\\');
    if (!name || _wcsicmp(++name, L"gta_sa.exe")) return;
    if (!IsOnlyGameProcess())
    {
        Log("[fast.asi] Font cleanup skipped: could not confirm single game instance.\n");
        return;
    }
    // GDI registrations can be shared. Never drain references from previous runs.
    const wchar_t* fonts[] = { L"gtaweap3.ttf", L"sampaux3.ttf" };
    for (const auto font : fonts)
    {
        if (wcslen(font) >= size_t(path + MAX_PATH - name)) continue;
        wcscpy(name, font);
        DWORD attr = GetFileAttributesW(path);
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) continue;
        BOOL released = RemoveFontResourceW(path);
        Log("[fast.asi] %ls: %s\n", font, released ? "released one registration" : "no registration released");
    }
}

// Reuse the already running startup worker. A newly created thread can
// miss the exit deadline while Windows is notifying loaded DLLs.
static HANDLE g_cleanupRequest = nullptr;
static HANDLE g_cleanupDone = nullptr;

static void FastExit_Now()
{
    if (g_cleanupRequest && g_cleanupDone && SetEvent(g_cleanupRequest))
        WaitForSingleObject(g_cleanupDone, 100);
    TerminateProcess(GetCurrentProcess(), 0);
}

static uint32_t g_dwIndirectThunkTarget = 0;

static bool PatchCallToHook(uintptr_t callSite, void* hookFn)
{
    uint8_t op[2] = { 0 };
    memcpy(op, (const void*)callSite, sizeof(op));
    uintptr_t hookAddr = (uintptr_t)hookFn;
    if (op[0] == 0xE8) // Direct relative call
    {
        int32_t rel = (int32_t)(hookAddr - (callSite + 5));
        BYTE patch[5];
        patch[0] = 0xE8;
        memcpy(&patch[1], &rel, 4);
        return MemPatch((void*)callSite, patch, 5);
    }
    if (op[0] == 0xFF && op[1] == 0x15) // Indirect call through pointer
    {
        g_dwIndirectThunkTarget = (uint32_t)hookAddr;
        BYTE patch[6];
        patch[0] = 0xFF;
        patch[1] = 0x15;
        uint32_t pTarget = (uint32_t)&g_dwIndirectThunkTarget;
        memcpy(&patch[2], &pTarget, 4);
        return MemPatch((void*)callSite, patch, 6);
    }
    return false;
}

static constexpr uintptr_t kStartupAudioCall = 0x00748D15;
static constexpr uintptr_t kFinishStartupAudio = 0x005078F0;
static constexpr uintptr_t kStartupCameraScript = 0x00A55FE2;
static ULONGLONG g_startupAttachTick = 0;
static long long g_titleFadeInMs = -1;
static long long g_titleFadeOutMs = -1;
static long long g_coreDataMs = -1;
static long long g_initialiseGameMs = -1;

static bool IsReadableGameImageRange(uintptr_t address, size_t size)
{
    MEMORY_BASIC_INFORMATION memory = {};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory)) ||
        memory.AllocationBase != GetModuleHandleW(nullptr) || memory.Type != MEM_IMAGE ||
        memory.State != MEM_COMMIT || (memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
        return false;

    const auto offset = address - reinterpret_cast<uintptr_t>(memory.BaseAddress);
    return offset < memory.RegionSize && size <= memory.RegionSize - offset;
}

static bool HookStockCall(uintptr_t site, uintptr_t target, void* hook)
{
    const auto* instruction = reinterpret_cast<const BYTE*>(site);
    if (!IsReadableGameImageRange(site, 5) || instruction[0] != 0xE8)
        return false;
    int32_t displacement;
    memcpy(&displacement, instruction + 1, sizeof(displacement));
    return site + 5 + displacement == target && PatchCallToHook(site, hook);
}

template<uintptr_t Target, long long& Elapsed>
static void __cdecl TimeTitleFade()
{
    const auto start = GetTickCount64();
    reinterpret_cast<void(__cdecl*)()>(Target)();
    Elapsed = static_cast<long long>(GetTickCount64() - start);
}

static void __cdecl TimeTitleFadeOut()
{
    constexpr uintptr_t holdInstruction = 0x005909AA;
    constexpr BYTE stockHold[] = {0xBE, 0xC8, 0, 0, 0, 0x90, 0xA1, 0x3C, 0x70, 0xC1, 0};
    constexpr uintptr_t holdCount = holdInstruction + 1;
    const bool shortened = GetModuleHandleW(L"samp.dll") &&
        IsReadableGameImageRange(holdInstruction, sizeof(stockHold)) &&
        memcmp(reinterpret_cast<const void*>(holdInstruction), stockHold, sizeof(stockHold)) == 0 &&
        MemWrite<DWORD>(holdCount, 60);

    TimeTitleFade<0x00590990, g_titleFadeOutMs>();
    if (shortened)
    {
        const bool restored = MemWrite<DWORD>(holdCount, 200);
        Log("[fast.asi] Startup title hold reduced from 200 to 60 frames. Stock count restored: %s.\n",
            restored ? "yes" : "no");
    }
}

static bool __cdecl TimeCoreData()
{
    const auto start = GetTickCount64();
    const bool ready = reinterpret_cast<bool(__cdecl*)()>(0x005BFA90)();
    g_coreDataMs = static_cast<long long>(GetTickCount64() - start);
    return ready;
}

static bool ShortenStartupFade(uintptr_t multiply, uintptr_t compare, BYTE branchDistance)
{
    constexpr BYTE stockMultiply[] = {0xD8, 0x0D, 0x80, 0x8C, 0x85, 0x00};
    const BYTE stockCompare[] = {0x83, 0xFE, 0x32, 0x0F, 0x82, branchDistance, 0xFF, 0xFF, 0xFF};
    static constexpr float fasterAlphaStep = 10.0f;
    if (!IsReadableGameImageRange(multiply, sizeof(stockMultiply)) ||
        !IsReadableGameImageRange(compare, sizeof(stockCompare)) ||
        memcmp(reinterpret_cast<const void*>(multiply), stockMultiply, sizeof(stockMultiply)) != 0 ||
        memcmp(reinterpret_cast<const void*>(compare), stockCompare, sizeof(stockCompare)) != 0)
        return false;

    if (!MemWrite<uintptr_t>(multiply + 2, reinterpret_cast<uintptr_t>(&fasterAlphaStep)))
        return false;
    if (MemWrite<BYTE>(compare + 2, 25))
        return true;

    MemWrite<uintptr_t>(multiply + 2, 0x00858C80);
    return false;
}

static bool RestoreStartupFade(uintptr_t multiply, uintptr_t compare)
{
    const bool restoredFrames = MemWrite<BYTE>(compare + 2, 50);
    const bool restoredAlpha = MemWrite<uintptr_t>(multiply + 2, 0x00858C80);
    return restoredFrames && restoredAlpha;
}

static void __cdecl TimeTitleFadeIn()
{
    constexpr uintptr_t multiply = 0x00590892;
    constexpr uintptr_t compare = 0x00590906;
    const bool shortened = GetModuleHandleW(L"samp.dll") && ShortenStartupFade(multiply, compare, 0x71);

    TimeTitleFade<0x00590860, g_titleFadeInMs>();
    if (shortened)
        Log("[fast.asi] Startup title fade-in shortened from 50 to 25 frames. Stock settings restored: %s.\n",
            RestoreStartupFade(multiply, compare) ? "yes" : "no");
}

static bool __cdecl TimeGameInitialisation(const char* dataFile)
{
    constexpr uintptr_t transitionHold = 0x00590AE4;
    constexpr BYTE stockHold[] = {0xBE, 0x14, 0, 0, 0, 0x8D, 0xA4, 0x24, 0, 0, 0, 0};
    constexpr uintptr_t holdCount = transitionHold + 1;
    const bool shortened = GetModuleHandleW(L"samp.dll") &&
        IsReadableGameImageRange(transitionHold, sizeof(stockHold)) &&
        memcmp(reinterpret_cast<const void*>(transitionHold), stockHold, sizeof(stockHold)) == 0 &&
        MemWrite<DWORD>(holdCount, 5);
    constexpr uintptr_t multiply = 0x00590B72;
    constexpr uintptr_t compare = 0x00590C2C;
    const bool shorterFade = GetModuleHandleW(L"samp.dll") && ShortenStartupFade(multiply, compare, 0x2B);

    const auto start = GetTickCount64();
    const bool ready = reinterpret_cast<bool(__cdecl*)(const char*)>(0x0053BC80)(dataFile);
    g_initialiseGameMs = static_cast<long long>(GetTickCount64() - start);
    if (shortened)
    {
        const bool restored = MemWrite<DWORD>(holdCount, 20);
        Log("[fast.asi] Startup loading-screen transition hold reduced from 20 to 5 frames. Stock count restored: %s.\n",
            restored ? "yes" : "no");
    }
    if (shorterFade)
        Log("[fast.asi] Startup loading-screen fade shortened from 50 to 25 frames. Stock settings restored: %s.\n",
            RestoreStartupFade(multiply, compare) ? "yes" : "no");
    return ready;
}

static void __fastcall FinishStartupAudio(void* audioEngine, void*)
{
    const ULONGLONG beforeAudio = GetTickCount64();
    using FinishLoadingFn = void(__thiscall*)(void*);
    reinterpret_cast<FinishLoadingFn>(kFinishStartupAudio)(audioEngine);
    if (!GetModuleHandleW(L"samp.dll"))
        return;

    Log("[fast.asi] Startup timing: %llu ms from ASI load to loading audio cleanup; cleanup took %llu ms.\n",
        beforeAudio - g_startupAttachTick, GetTickCount64() - beforeAudio);
    Log("[fast.asi] Early startup timing (ms, -1 if unobserved): title fade-in=%lld, core data=%lld, "
        "title fade-out=%lld, game initialisation=%lld.\n",
        g_titleFadeInMs, g_coreDataMs, g_titleFadeOutMs, g_initialiseGameMs);

    // Stock startup camera commands: WAIT 500, fade in, then branch back.
    constexpr BYTE startupCamera[] = {
        0x01, 0x00, 0x05, 0xF4, 0x01, 0x6A, 0x01, 0x05, 0xE8, 0x03,
        0x04, 0x01, 0x02, 0x00, 0x01, 0xA2, 0xC6, 0x00, 0x00
    };
    if (!IsReadableGameImageRange(kStartupCameraScript, sizeof(startupCamera)) ||
        memcmp(reinterpret_cast<const void*>(kStartupCameraScript), startupCamera, sizeof(startupCamera)) != 0)
    {
        Log("[fast.asi] Startup camera wait left unchanged (script differs).\n");
        return;
    }

    // WAIT 0 still yields. Keep the fade command and shorten its duration to 250 ms.
    constexpr BYTE timing[] = {0, 0, 0x6A, 0x01, 0x05, 0xFA, 0};
    if (MemPatch(reinterpret_cast<void*>(kStartupCameraScript + 3), timing, sizeof(timing)))
        Log("[fast.asi] Startup camera wait shortened from 500 ms to one frame. Fade shortened from 1000 ms to 250 ms.\n");
}

static void InstallStartupCameraWait()
{
    if (!HookStockCall(kStartupAudioCall, kFinishStartupAudio, reinterpret_cast<void*>(&FinishStartupAudio)))
    {
        Log("[fast.asi] Startup camera wait hook skipped (startup call unavailable).\n");
        return;
    }

    HookStockCall(0x00748C2B, 0x00590860, reinterpret_cast<void*>(&TimeTitleFadeIn));
    HookStockCall(0x00748C3F, 0x005BFA90, reinterpret_cast<void*>(&TimeCoreData));
    HookStockCall(0x00748C9A, 0x00590990, reinterpret_cast<void*>(&TimeTitleFadeOut));
    HookStockCall(0x0053E58E, 0x0053BC80, reinterpret_cast<void*>(&TimeGameInitialisation));
}

struct SampExitVersionInfo {
    DWORD dwEntryPoint;
    const char* szName;
    uint32_t dwUnloadGetTickCountRva;
};

static const SampExitVersionInfo kSampExitVersions[] = {
    { 0x031DF13, "0.3.7-R1",   0x000B28DE },
    { 0x03195DD, "0.3.7-R2",   0x00000000 },
    { 0x00CC490, "0.3.7-R3",   0x000C46EB },
    { 0x00CC4D0, "0.3.7-R3-1", 0x000C472B },
    { 0x00CBCB0, "0.3.7-R4",   0x000C3EBB },
    { 0x00CBCD0, "0.3.7-R4-2", 0x000C3EEA },
    { 0x00CBC90, "0.3.7-R5-1", 0x000C3EAA },
    { 0x00FDB60, "0.3.DL-R1",  0x000C557B },
};

static bool InstallSampFastExitHook(HMODULE hSamp)
{
    if (!hSamp) return false;
    uintptr_t dwSamp = (uintptr_t)hSamp;

    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)hSamp;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)(dwSamp + dos->e_lfanew);
    DWORD ep = nt->OptionalHeader.AddressOfEntryPoint;

    for (size_t i = 0; i < sizeof(kSampExitVersions) / sizeof(kSampExitVersions[0]); i++)
    {
        const SampExitVersionInfo& ver = kSampExitVersions[i];
        if (ver.dwEntryPoint == ep)
        {
            if (ver.dwUnloadGetTickCountRva != 0)
            {
                if (PatchCallToHook(dwSamp + ver.dwUnloadGetTickCountRva, (void*)FastExit_Now))
                {
                    Log("[fast.asi] Installed SA-MP %s instant /q FastExit hook at dwSamp+0x%08X\n", ver.szName, ver.dwUnloadGetTickCountRva);
                    return true;
                }
            }
            return true;
        }
    }
    return false;
}

// Background thread waiting for samp.dll to patch delays, streaming, and FastExit
static DWORD WINAPI SampWatchThread(LPVOID)
{
    // Pin only while the worker remains in this module until process exit.
    HMODULE self = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCSTR>(&SampWatchThread), &self))
    {
        g_cleanupDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_cleanupRequest = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    bool bDelaysDone = false;
    bool bSleepDone = false;
    bool bExitDone = false;

    for (int i = 0; i < 5000; i++)
    {
        HMODULE hSamp = GetModuleHandleA("samp.dll");
        if (hSamp != NULL)
        {
            if (!bSleepDone)
            {
                bSleepDone = InstallSampSleepHook(hSamp);
            }
            if (!bDelaysDone)
            {
                bDelaysDone = PatchSampAllDelays(hSamp);
            }
            if (!bExitDone)
            {
                bExitDone = InstallSampFastExitHook(hSamp);
            }
            if (bDelaysDone && bSleepDone && bExitDone)
            {
                Log("[fast.asi] All SA-MP connection, streaming, and FastExit hooks active!\n");
                break;
            }
        }
        if (g_cleanupRequest && g_cleanupDone) {
            if (WaitForSingleObject(g_cleanupRequest, 5) == WAIT_OBJECT_0) break;
        } else Sleep(5);
    }
    if (bExitDone && g_cleanupRequest && g_cleanupDone &&
        WaitForSingleObject(g_cleanupRequest, INFINITE) == WAIT_OBJECT_0)
    {
        __try { ReleaseSampFonts(); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
        SetEvent(g_cleanupDone);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        g_startupAttachTick = GetTickCount64();
        DisableThreadLibraryCalls(hModule);
        InitLogPath(hModule);

        g_dwMainThreadId = GetCurrentThreadId();

        // Set 1ms OS scheduler granularity (eliminates 15.6ms Sleep(1) stalls)
        timeBeginPeriod(1);

        FILE* f = fopen(g_logPath, "w");
        if (f)
        {
            fputs("[fast.asi] Initializing fast.asi v2.4 (Fast Connect + Spawn Streaming + FastExit)...\n", f);
            fclose(f);
        }

        // Make GTA SA code segment writable
        DWORD oldProtect;
        VirtualProtect((LPVOID)0x401000, 0x4B0000, PAGE_EXECUTE_READWRITE, &oldProtect);

        InstallFileBufferingHooks();
        InstallStartupCameraWait();

        HANDLE hWatch = CreateThread(NULL, 0, SampWatchThread, NULL, 0, NULL);
        if (hWatch)
        {
            CloseHandle(hWatch);
        }
    }
    else if (ul_reason_for_call == DLL_PROCESS_DETACH)
    {
        timeEndPeriod(1);
    }
    return TRUE;
}
