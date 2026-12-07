#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

/*
 * Vehicle2.asi v1.4 by moduri.ro
 * Generic Vehicle HD Texture Dictionary Loader for GTA San Andreas & SA-MP.
 *
 * 1. SA-MP Addon Coexistence & Conflict Prevention:
 *    Detects if SA-MP Addon (samp.asi / sampar.dll) is installed or if the
 *    engine's vehicle streaming call is already hooked. If SA-MP Addon is
 *    present, Vehicle2 gracefully yields so no double-hooking occurs.
 * 2. Standalone Redirection:
 *    In clean GTA / standard SA-MP environments without SA-MP Addon,
 *    redirects generic vehicle texture loading from vehicle.txd to
 *    MODELS\GENERIC\VEHICLE2.TXD (patches 0x00869AD4 and 0x005B8F59).
 * 3. Texture Verification & Self-Healing Auto-Repair:
 *    Ensures models\generic\vehicle2.txd contains all 19 standard vanilla
 *    textures (including vehiclegrunge256 and platecharset) so custom packs
 *    never cause crashes.
 * 4. Dual Crash Guards:
 *    - 0x005D5BE5 (CVehicle::InitialiseDirtTextures)
 *    - 0x006FD520 (CCustomCarPlateMgr::Initialise)
 */

#pragma comment(linker, "/EXPORT:vehicle2_info=_vehicle2_info@0")

extern "C" __declspec(dllexport) const char* __stdcall vehicle2_info()
{
    return "Vehicle2.asi v1.4 by moduri.ro - Generic Vehicle HD Texture Loader";
}

static char g_szLogPath[MAX_PATH] = "vehicle2.log";

static void Log(const char* fmt, ...)
{
    char buf[512];
    va_list va;
    va_start(va, fmt);
    vsnprintf(buf, sizeof(buf), fmt, va);
    va_end(va);

    FILE* f = fopen(g_szLogPath, "a");
    if (f)
    {
        fputs(buf, f);
        fflush(f);
        fclose(f);
    }
}

static const char g_szVehicle2Txd[] = "MODELS\\GENERIC\\VEHICLE2.TXD";

typedef void* (__cdecl *RwTextureRead_t)(const char* name, const char* mask);
static RwTextureRead_t g_OrigRwTextureRead_Dirt = (RwTextureRead_t)0x007F3AC0;
static RwTextureRead_t g_OrigRwTextureRead_Plate = (RwTextureRead_t)0x007F3AC0;

static void* __cdecl Hooked_RwTextureRead_Dirt(const char* name, const char* mask)
{
    void* pTex = g_OrigRwTextureRead_Dirt(name, mask);
    if (pTex)
    {
        Log("[vehicle2.asi] RwTextureRead('%s') -> %p (SUCCESS)\n", name ? name : "texture", pTex);
        return pTex;
    }

    Log("[vehicle2.asi] WARNING: RwTextureRead('%s') returned NULL in InitialiseDirtTextures! Resolving fallback...\n",
        name ? name : "texture");

    pTex = g_OrigRwTextureRead_Dirt("vehiclegeneric256", mask);
    if (!pTex) pTex = g_OrigRwTextureRead_Dirt("vehiclespecdot64", mask);
    if (!pTex) pTex = g_OrigRwTextureRead_Dirt("vehicletyres128", mask);

    if (pTex)
    {
        Log("[vehicle2.asi] Fallback texture provided -> %p (0x005D5BEC crash prevented)\n", pTex);
    }
    return pTex;
}

static void* __cdecl Hooked_RwTextureRead_Plate(const char* name, const char* mask)
{
    void* pTex = g_OrigRwTextureRead_Plate(name, mask);
    if (pTex)
    {
        Log("[vehicle2.asi] RwTextureRead('%s') -> %p (SUCCESS)\n", name ? name : "texture", pTex);
        return pTex;
    }

    Log("[vehicle2.asi] WARNING: RwTextureRead('%s') returned NULL in CustomCarPlateMgr! Resolving fallback...\n",
        name ? name : "texture");

    pTex = g_OrigRwTextureRead_Plate("vehiclegeneric256", mask);
    if (!pTex) pTex = g_OrigRwTextureRead_Plate("vehiclespecdot64", mask);
    if (!pTex) pTex = g_OrigRwTextureRead_Plate("vehicletyres128", mask);

    if (pTex)
    {
        Log("[vehicle2.asi] Fallback texture provided -> %p (0x006FD525 crash prevented)\n", pTex);
    }
    return pTex;
}

static bool DetectSampAddon(const char* szGameDir)
{
    // 1. Check if SA-MP Addon modules are loaded in memory
    if (GetModuleHandleA("samp.asi") != NULL || GetModuleHandleA("sampar.dll") != NULL)
    {
        return true;
    }

    // 2. Check if SA-MP Addon files exist in the game directory
    char szPath[MAX_PATH];
    snprintf(szPath, sizeof(szPath), "%ssamp.asi", szGameDir);
    if (GetFileAttributesA(szPath) != INVALID_FILE_ATTRIBUTES)
    {
        return true;
    }

    snprintf(szPath, sizeof(szPath), "%ssampar.dll", szGameDir);
    if (GetFileAttributesA(szPath) != INVALID_FILE_ATTRIBUTES)
    {
        return true;
    }

    return false;
}

// 19 standard generic textures GTA SA expects in generic vehicle dictionary
static const char* const g_RequiredVehicleTextures[] = {
    "platecharset",
    "vehiclegrunge256",
    "vehiclegeneric256",
    "plateback1",
    "plateback2",
    "plateback3",
    "carplate",
    "carpback",
    "vehiclelights128",
    "vehiclelightson128",
    "vehicletyres128",
    "vehiclesteering128",
    "vehiclespecdot64",
    "vehicleshatter128",
    "vehiclescratch64",
    "vehiclepoldecals128",
    "vehicleenvmap128",
    "vehicledash32",
    "xvehicleenv128"
};

// Auto-repair missing vanilla vehicle textures in vehicle2.txd
static void EnsureAllVehicleTextures(const char* szVeh2Path, const char* szGameDir)
{
    FILE* f2 = fopen(szVeh2Path, "rb");
    if (!f2) return;

    fseek(f2, 0, SEEK_END);
    long size2 = ftell(f2);
    fseek(f2, 0, SEEK_SET);

    if (size2 < 64)
    {
        fclose(f2);
        return;
    }

    uint8_t* pBuf2 = (uint8_t*)malloc(size2);
    if (!pBuf2)
    {
        fclose(f2);
        return;
    }

    fread(pBuf2, 1, size2, f2);
    fclose(f2);

    const int numRequired = sizeof(g_RequiredVehicleTextures) / sizeof(g_RequiredVehicleTextures[0]);
    const char* missingTextures[numRequired];
    int missingCount = 0;

    for (int r = 0; r < numRequired; r++)
    {
        const char* reqName = g_RequiredVehicleTextures[r];
        size_t reqLen = strlen(reqName);
        bool bFound = false;

        for (long i = 0; i <= size2 - (long)reqLen; i++)
        {
            if (memcmp(pBuf2 + i, reqName, reqLen) == 0)
            {
                bFound = true;
                break;
            }
        }

        if (!bFound)
        {
            missingTextures[missingCount++] = reqName;
        }
    }

    if (missingCount == 0)
    {
        Log("[vehicle2.asi] %s contains all %d standard vehicle textures (size: %ld bytes)\n",
            szVeh2Path, numRequired, size2);
        free(pBuf2);
        return;
    }

    Log("[vehicle2.asi] %s is missing %d standard texture(s), attempting auto-repair from auxiliary TXDs...\n",
        szVeh2Path, missingCount);

    const char* candidateFiles[] = {
        "models\\generic\\vehicle3.txd",
        "models\\generic\\vehicle.txd"
    };

    uint8_t* pAccumulatedChunks = NULL;
    uint32_t totalInjectedBytes = 0;
    int successfullyInjectedCount = 0;

    for (int m = 0; m < missingCount; m++)
    {
        const char* targetName = missingTextures[m];
        size_t targetLen = strlen(targetName);
        uint8_t* pFoundChunk = NULL;
        uint32_t foundChunkSize = 0;

        for (int c = 0; c < 2; c++)
        {
            char szCandidate[MAX_PATH];
            snprintf(szCandidate, sizeof(szCandidate), "%s%s", szGameDir, candidateFiles[c]);

            FILE* fc = fopen(szCandidate, "rb");
            if (!fc) continue;

            fseek(fc, 0, SEEK_END);
            long sourceSize = ftell(fc);
            fseek(fc, 0, SEEK_SET);

            uint8_t* pSourceBuf = (uint8_t*)malloc(sourceSize);
            if (!pSourceBuf)
            {
                fclose(fc);
                continue;
            }

            fread(pSourceBuf, 1, sourceSize, fc);
            fclose(fc);

            uint32_t pos = 12;
            if (pos + 12 < (uint32_t)sourceSize)
            {
                uint32_t structLen = *(uint32_t*)(pSourceBuf + pos + 4);
                pos += 12 + structLen;
            }

            while (pos + 12 <= (uint32_t)sourceSize)
            {
                uint32_t chunkId = *(uint32_t*)(pSourceBuf + pos);
                uint32_t chunkSize = *(uint32_t*)(pSourceBuf + pos + 4);

                if (chunkId == 0x15)
                {
                    if (pos + 12 + chunkSize <= (uint32_t)sourceSize)
                    {
                        for (uint32_t j = pos + 12; j < pos + 12 + chunkSize - targetLen; j++)
                        {
                            if (memcmp(pSourceBuf + j, targetName, targetLen) == 0)
                            {
                                foundChunkSize = 12 + chunkSize;
                                pFoundChunk = (uint8_t*)malloc(foundChunkSize);
                                if (pFoundChunk)
                                {
                                    memcpy(pFoundChunk, pSourceBuf + pos, foundChunkSize);
                                }
                                break;
                            }
                        }
                    }
                    if (pFoundChunk) break;
                    pos += 12 + chunkSize;
                }
                else
                {
                    pos++;
                }
            }

            free(pSourceBuf);
            if (pFoundChunk)
            {
                Log("[vehicle2.asi] Extracted '%s' from %s (%u bytes)\n", targetName, szCandidate, foundChunkSize);
                break;
            }
        }

        if (pFoundChunk)
        {
            uint8_t* pNewAccum = (uint8_t*)realloc(pAccumulatedChunks, totalInjectedBytes + foundChunkSize);
            if (pNewAccum)
            {
                pAccumulatedChunks = pNewAccum;
                memcpy(pAccumulatedChunks + totalInjectedBytes, pFoundChunk, foundChunkSize);
                totalInjectedBytes += foundChunkSize;
                successfullyInjectedCount++;
            }
            free(pFoundChunk);
        }
        else
        {
            Log("[vehicle2.asi] Could not locate '%s' in auxiliary TXD files\n", targetName);
        }
    }

    if (successfullyInjectedCount > 0 && pAccumulatedChunks)
    {
        uint32_t extPos = (uint32_t)(size2 - 12);
        uint32_t newSize = (uint32_t)size2 + totalInjectedBytes;
        uint8_t* pNewBuf = (uint8_t*)malloc(newSize);

        if (pNewBuf)
        {
            memcpy(pNewBuf, pBuf2, extPos);
            memcpy(pNewBuf + extPos, pAccumulatedChunks, totalInjectedBytes);
            memcpy(pNewBuf + extPos + totalInjectedBytes, pBuf2 + extPos, 12);

            *(uint32_t*)(pNewBuf + 4) = newSize - 12;
            *(uint16_t*)(pNewBuf + 24) = *(uint16_t*)(pBuf2 + 24) + successfullyInjectedCount;

            FILE* fOut = fopen(szVeh2Path, "wb");
            if (fOut)
            {
                fwrite(pNewBuf, 1, newSize, fOut);
                fclose(fOut);
                Log("[vehicle2.asi] Successfully auto-repaired %s (new size: %u bytes, textures: %u)\n",
                    szVeh2Path, newSize, *(uint16_t*)(pNewBuf + 24));
            }
            else
            {
                Log("[vehicle2.asi] ERROR: Failed to write repaired %s\n", szVeh2Path);
            }
            free(pNewBuf);
        }
        free(pAccumulatedChunks);
    }

    free(pBuf2);
}

static void ApplyGenericVehicleTxdPatch()
{
    char szGameDir[MAX_PATH];
    GetModuleFileNameA(NULL, szGameDir, MAX_PATH);
    char* pSlash = strrchr(szGameDir, '\\');
    if (pSlash) *(pSlash + 1) = '\0';

    char szModDir[MAX_PATH] = { 0 };
    HMODULE hSelf = NULL;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&ApplyGenericVehicleTxdPatch), &hSelf) && hSelf)
    {
        GetModuleFileNameA(hSelf, szModDir, MAX_PATH);
        char* pModSlash = strrchr(szModDir, '\\');
        if (pModSlash) *(pModSlash + 1) = '\0';
    }
    snprintf(g_szLogPath, sizeof(g_szLogPath), "%svehicle2.log", szModDir[0] ? szModDir : szGameDir);

    Log("[vehicle2.asi] === Initializing Vehicle2.asi v1.4 by moduri.ro ===\n");
    Log("[vehicle2.asi] Game directory: %s\n", szGameDir);

    // 1. Check if SA-MP Addon is present
    if (DetectSampAddon(szGameDir))
    {
        Log("[vehicle2.asi] SA-MP Addon detected (samp.asi / sampar.dll)!\n");
        Log("[vehicle2.asi] Generic vehicle texture redirection is already natively handled by SA-MP Addon.\n");
        Log("[vehicle2.asi] Yielding to SA-MP Addon (skipping in-memory hooks to prevent conflicts).\n");
        return;
    }

    // 2. Check if the engine address is already patched by another mod
    uint8_t pushOpcode = *(uint8_t*)0x005B8F58;
    uint32_t pushOperand = *(uint32_t*)0x005B8F59;
    if (pushOpcode != 0x68 || (pushOperand != 0x00869AD4 && pushOperand != (uint32_t)g_szVehicle2Txd))
    {
        Log("[vehicle2.asi] CStreaming::Init2() at 0x005B8F58 is already modified by another plugin (operand: 0x%08X). Skipping.\n",
            pushOperand);
        return;
    }

    char szVeh2[MAX_PATH];
    snprintf(szVeh2, sizeof(szVeh2), "%smodels\\generic\\vehicle2.txd", szGameDir);

    if (GetFileAttributesA(szVeh2) == INVALID_FILE_ATTRIBUTES)
    {
        Log("[vehicle2.asi] %s not found - keeping vanilla vehicle.txd\n", szVeh2);
        return;
    }

    // Verify and auto-repair all standard vehicle textures in vehicle2.txd
    EnsureAllVehicleTextures(szVeh2, szGameDir);

    DWORD oldProt;

    // 1. Patch the string in .rdata at 0x00869AD4 ("MODELS\GENERIC\VEHICLE.TXD" -> "MODELS\GENERIC\VEHICLE2.TXD")
    if (VirtualProtect((void*)0x00869AD4, 28, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        memcpy((void*)0x00869AD4, "MODELS\\GENERIC\\VEHICLE2.TXD", 28);
        VirtualProtect((void*)0x00869AD4, 28, oldProt, &oldProt);
        Log("[vehicle2.asi] Patched generic TXD path at 0x00869AD4\n");
    }

    // 2. Patch the push operand at 0x005B8F59 in CStreaming::Init2()
    if (VirtualProtect((void*)0x005B8F59, 4, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        *(const char**)0x005B8F59 = g_szVehicle2Txd;
        VirtualProtect((void*)0x005B8F59, 4, oldProt, &oldProt);
        Log("[vehicle2.asi] Patched CStreaming::Init2() push operand at 0x005B8F59\n");
    }

    // 3. Hook RwTextureRead at 0x005D5BE5 in CVehicle::InitialiseDirtTextures
    uintptr_t callDirtAddr = 0x005D5BE5;
    if (VirtualProtect((void*)callDirtAddr, 5, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        int32_t currentRel = *(int32_t*)(callDirtAddr + 1);
        g_OrigRwTextureRead_Dirt = (RwTextureRead_t)(callDirtAddr + 5 + currentRel);

        int32_t newRel = (int32_t)((uintptr_t)Hooked_RwTextureRead_Dirt - (callDirtAddr + 5));
        *(int32_t*)(callDirtAddr + 1) = newRel;
        VirtualProtect((void*)callDirtAddr, 5, oldProt, &oldProt);
        Log("[vehicle2.asi] Installed dirt crash guard hook at 0x005D5BE5 (target: %p, orig: %p)\n",
            Hooked_RwTextureRead_Dirt, g_OrigRwTextureRead_Dirt);
    }

    // 4. Hook RwTextureRead at 0x006FD520 in CCustomCarPlateMgr::Initialise
    uintptr_t callPlateAddr = 0x006FD520;
    if (VirtualProtect((void*)callPlateAddr, 5, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        int32_t currentRel = *(int32_t*)(callPlateAddr + 1);
        g_OrigRwTextureRead_Plate = (RwTextureRead_t)(callPlateAddr + 5 + currentRel);

        int32_t newRel = (int32_t)((uintptr_t)Hooked_RwTextureRead_Plate - (callPlateAddr + 5));
        *(int32_t*)(callPlateAddr + 1) = newRel;
        VirtualProtect((void*)callPlateAddr, 5, oldProt, &oldProt);
        Log("[vehicle2.asi] Installed car plate crash guard hook at 0x006FD520 (target: %p, orig: %p)\n",
            Hooked_RwTextureRead_Plate, g_OrigRwTextureRead_Plate);
    }

    Log("[vehicle2.asi] Vehicle2 generic texture redirection active and ready!\n");
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    if (ul_reason_for_call == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        ApplyGenericVehicleTxdPatch();
    }
    return TRUE;
}
