#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/GPUResources.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Modules/ModularFeature.h"

// Source-level request for a shader program. The request is intentionally
// backend- and compiler-agnostic; the provider owns translation from source
// language to the active RHI backend's binary format.
struct FShaderProgramSourceDesc
{
    FString VertexSourcePath;
    FString FragmentSourcePath;

    // Optional generated/in-memory source. A provider materializes it only when
    // the corresponding source path is not supplied.
    FString VertexSource;
    FString FragmentSource;

    FString VertexEntryPoint;
    FString FragmentEntryPoint;
    FString WorkingDirectory;
    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;
    FString DebugName;

    // Primarily useful for inspecting generated intermediate shader source.
    bool bKeepIntermediate = false;
};

// Runtime shader-program creation contract. Implementations live in a compiler
// module; Engine obtains the provider and injects it into rendering consumers.
class RenderCore_API IShaderProgramFactory : public IModularFeature
{
public:
    static const char* GetModularFeatureName() { return "ShaderProgramFactory"; }


public:
    virtual ~IShaderProgramFactory() = default;

    virtual bool CreateProgram(
        IRHIDevice& Device,
        const FShaderProgramSourceDesc& Desc,
        FShaderProgram& OutProgram) = 0;
};
