#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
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
 * Ultra-fast startup, instant loading, zero-freeze spawn & instant fast exit for GTA San Andreas & SA-MP.
 *
 * Architecture:
 *   1. Clean FastLoader Engine:
 *      - Skips legal info fade-in, display wait, fade-out, and splash loading delays
 *      - Preserves 100% of native ESC pause menu & SAMPFUNCS splash compatibility
 *   2. Windows OS RAM File Cache (SA-MP Addon Method):
 *      - Strips FILE_FLAG_NO_BUFFERING on CreateFileA/W so Windows caches .img archives in RAM
 *   3. SA-MP Zero-Freeze Spawn Streaming Suite:
 *      - Universal Sleep IAT pump in samp.dll calling CStreaming::Update (0x0040E670)
 *      - Eliminates the 1-2s freeze right after "Connected. Joining the game..."
 *   4. SA-MP Zero-Delay Suite:
 *      - Instant connection trigger (.poop1 at dwSamp + 0x2D3C45 and .text at 0x8A3E)
 *      - Connects on Frame 0 immediately without waiting 3000ms
 *   5. FastExit Instant Zero-Freeze Exit Suite:
 *      - SA-MP /q & /quit instant kernel termination across SA-MP versions (R1..R5, DL)
 */

#pragma comment(linker, "/EXPORT:fast_info=_fast_info@0")

extern "C" __declspec(dllexport) const char* __stdcall fast_info()
{
    return "fast.asi v2.4 by moduri.ro - Clean Fastload, Zero-Freeze Spawn & Instant FastExit";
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
// 1. Clean FastLoader Engine (Instant Intro & Legal Screen Skip)
// --------------------------------------------------------------------------
static void ApplyFastloadPatches()
{
    // Skip legal info fade-in (1.0 US: 0x748C2B, 1.01: 0x748C7B)
    if (CheckByte(0x748C2B, 0xE8))
    {
        MemNop((void*)0x748C2B, 5);
    }
    else if (CheckByte(0x748C7B, 0xE8))
    {
        MemNop((void*)0x748C7B, 5);
    }

    // Set legal info display duration to 1 millisecond
    if (CheckByte(0x5909AA, 0xBE))
    {
        MemWrite<int>(0x5909AB, 1);
    }

    // Skip legal info fade-out (JMP +0x8D)
    if (CheckByte(0x590A1D, 0xBE))
    {
        BYTE jmpOp = 0xE9;
        int jmpOffset = 0x0000008D;
        MemPatch((void*)0x590A1D, &jmpOp, 1);
        MemPatch((void*)0x590A1E, &jmpOffset, 4);
    }

    // Skip loading screen delay (JMP +0x140)
    if (CheckByte(0x590AF0, 0xA1))
    {
        BYTE jmpOp = 0xE9;
        int jmpOffset = 0x00000140;
        MemPatch((void*)0x590AF0, &jmpOp, 1);
        MemPatch((void*)0x590AF1, &jmpOffset, 4);
    }

    Log("[fast.asi] Applied clean FastLoader patches (legal and splash screen delays removed)\n");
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
static void FastExit_Now()
{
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
        Sleep(5);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        InitLogPath(hModule);

        g_dwMainThreadId = GetCurrentThreadId();

        // Set 1ms OS scheduler granularity (eliminates 15.6ms Sleep(1) stalls)
        timeBeginPeriod(1);

        FILE* f = fopen(g_logPath, "w");
        if (f)
        {
            fputs("[fast.asi] Initializing fast.asi v2.4 (Fastload + Instant Connect + Zero-Freeze Spawn + FastExit)...\n", f);
            fclose(f);
        }

        // Make GTA SA code segment writable
        DWORD oldProtect;
        VirtualProtect((LPVOID)0x401000, 0x4B0000, PAGE_EXECUTE_READWRITE, &oldProtect);

        InstallFileBufferingHooks();
        ApplyFastloadPatches();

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
