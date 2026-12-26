#pragma once

#include "EngineAPI.h"
#include "Containers/String.h"

#include <cstdint>

class REngine;
class RWorld;
class RGameInstance;
enum class EWorldContextType : uint8_t;

// A .tmap file is a dedicated world package. It stores one RWorld object graph;
// the live RWorld remains an RObject owned by the Engine, not an RAsset.
class Engine_API FWorldPackageManager final
{
public:
    static bool SaveWorld(
        REngine& Engine,
        RWorld& World,
        const FString& PackagePath,
        FString* OutError = nullptr);

    static RWorld* LoadWorld(
        REngine& Engine,
        const FString& PackagePath,
        EWorldContextType Type,
        RGameInstance* InGameInstance = nullptr,
        FString* OutError = nullptr);
};
