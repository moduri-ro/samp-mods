#pragma once
#include <windows.h>
#include <cstdint>

struct PetTransform
{
    float offX = 0.0f;
    float offY = 0.0f;
    float offZ = 0.0f;
    float rotX = 0.0f;
    float rotY = 0.0f;
    float rotZ = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float scaleZ = 1.0f;
};

struct ActivePetInfo
{
    bool         found         = false;
    int          slot          = -1;
    int          modelId       = 0;
    int          bone          = 0;
    int          skinId        = -1;
    bool         hasSavedEntry = false;
    PetTransform current       = {};
    PetTransform serverDefault = {};
};

namespace PetBridge
{
    void Initialize();
    void Process();

    bool IsSupportedPetModel(int modelId);
    const char* GetModelLabel(int modelId);
    int GetActiveAccessoryCount();
    ActivePetInfo GetActiveLocalPet(int activeIndex = 0);

    bool HasSavedPosition(int skinId, int modelId);
    bool BeginEdit(PetTransform& outInitial, ActivePetInfo& outPetInfo, int activeIndex = 0);
    void ApplyPreview(int slot, const PetTransform& tx);
    void SaveEdit(int skinId, int modelId, const PetTransform& tx);
    void ResetSkinPosition(int slot, int skinId, int modelId);
    void CancelEdit(int slot, const PetTransform& prior);
}
