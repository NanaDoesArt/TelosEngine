#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/GPUResources.h"
#include "RenderCore/RenderDevice.h"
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
    FString ComputeSourcePath;

    // Optional generated/in-memory source. A provider materializes it only when
    // the corresponding source path is not supplied.
    FString VertexSource;
    FString FragmentSource;
    FString ComputeSource;

    FString VertexEntryPoint;
    FString FragmentEntryPoint;
    FString ComputeEntryPoint;
    // Stable project-relative path below Content/Shaders, e.g. Basic/Surface.slang.
    // When omitted, the shader provider derives it from the source path.
    FString ShaderSourceIdentity;
    FString WorkingDirectory;
    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;
    FString DebugName;

    // Preserve generated target output artifacts for inspection.
    bool bKeepIntermediate = false;

    bool IsCompute() const
    {
        return !ComputeSourcePath.IsEmpty() || !ComputeSource.IsEmpty()
            || !ComputeEntryPoint.IsEmpty();
    }

    bool IsGraphics() const
    {
        return (!VertexSourcePath.IsEmpty() || !VertexSource.IsEmpty())
            && (!FragmentSourcePath.IsEmpty() || !FragmentSource.IsEmpty())
            && !VertexEntryPoint.IsEmpty()
            && !FragmentEntryPoint.IsEmpty();
    }
};

// Runtime shader-program creation contract. Implementations live in a compiler
// module; Engine obtains the provider and injects it into rendering consumers.
class RenderCore_API IShaderProgramFactory : public IModularFeature
{
public:
    static const char* GetModularFeatureName();

    virtual ~IShaderProgramFactory();

    virtual bool CreateProgram(
        FRenderDevice& Device,
        const FShaderProgramSourceDesc& Desc,
        FShaderProgram& OutProgram) = 0;
};
