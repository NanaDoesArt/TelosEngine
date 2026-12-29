#pragma once

#include "EngineAPI.h"
#include "Object/Object.h"
#include "Assets/Asset.h"
#include "AssetReference.h"
#include "RenderCore/Material.h"

#include "MaterialInterface.generated.h"

#include <cstdint>

// One serialized material default or instance override. Uniform payloads are
// tightly packed scalar/vector values; texture parameters store an asset path.
// The RenderCore material converts names to program-owned bindings only after
// a backend-specific program has been resolved.
struct FMaterialParameter
{
    FString Name;
    EMaterialParameterType Type = EMaterialParameterType::Float;
    uint16_t Count = 1;
    TArray<uint8_t> Data;
    FAssetReference Texture;

    bool Serialize(FArchive& Ar);
    bool IsTexture() const { return Type == EMaterialParameterType::Texture2D; }
};

RCLASS(Abstract)
class Engine_API RMaterialInterface : public RAsset
{
    GENERATED()

public:
    const TArray<FMaterialParameter>& GetParameters() const { return Parameters; }
    const FMaterialParameter* FindParameter(const FString& Name) const;

    bool SetParameterData(
        const FString& Name,
        EMaterialParameterType Type,
        const void* Data,
        uint32_t Size,
        uint16_t Count = 1);
    bool SetFloatParameter(const FString& Name, float Value);
    bool SetIntParameter(const FString& Name, int32_t Value);
    bool SetUIntParameter(const FString& Name, uint32_t Value);
    bool SetVectorParameter(const FString& Name, const float* Values, uint8_t ComponentCount);
    bool SetIntVectorParameter(const FString& Name, const int32_t* Values, uint8_t ComponentCount);
    bool SetUIntVectorParameter(const FString& Name, const uint32_t* Values, uint8_t ComponentCount);
    bool SetColorParameter(const FString& Name, const float RGBA[4]);
    bool SetTextureParameter(const FString& Name, const FString& TextureAssetPath);
    bool RemoveParameter(const FString& Name);
    void ClearParameters();

    void GatherAssetDependencies(TArray<FString>& OutPaths) const override;
    void Serialize(FArchive& Ar) override;

private:
    TArray<FMaterialParameter> Parameters;
};
