#pragma once

#include "RenderCoreAPI.h"
#include "Modules/ModularFeature.h"
#include "RenderCore/GPUResources.h"
#include "Containers/Array.h"
#include "Containers/String.h"

// Source-level request for a shader program. The request is intentionally
// backend- and compiler-agnostic; the registered provider owns translation from
// source language to the active RHI backend's binary format.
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

// Runtime shader-program creation is a modular feature so render consumers depend
// only on RenderCore. The provider may use any source compiler or backend toolchain.
class RenderCore_API IShaderProgramFactory : public IModularFeature
{
public:
    static const char* GetModularFeatureName()
    {
        return "ShaderProgramFactory";
    }

    virtual bool CreateProgram(
        IRHIDevice& Device,
        const FShaderProgramSourceDesc& Desc,
        FShaderProgram& OutProgram) = 0;
};
