#pragma once

#include "EngineAPI.h"
#include "RenderCore/Material.h"

class RMaterialInterface;
class REngine;

// Resolves authored material assets and their path-backed dependencies into
// renderer-independent state. All asset/object access happens on the Game Thread.
class Engine_API FMaterialResolver final
{
public:
    static bool Resolve(
        RMaterialInterface* Material,
        REngine* Engine,
        TSharedPtr<const FMaterial>& OutMaterial,
        FString* OutError = nullptr);

    // Compatibility overload for callers that need a value-owned material.
    static bool Resolve(
        RMaterialInterface* Material,
        REngine* Engine,
        FMaterial& OutMaterial,
        FString* OutError = nullptr);
};
