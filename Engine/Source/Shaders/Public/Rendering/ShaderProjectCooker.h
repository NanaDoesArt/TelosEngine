#pragma once

#include "ShadersAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"
#include "Rendering/ShaderCompiler.h"

// Describes one project-wide shader cook. Shader source files and entry points
// are discovered by Engine::Shaders; callers only identify the project's roots
// and the target backends the project intends to support.
struct FShaderProjectCookDesc
{
    FString SourceDirectory;
    // Optional namespace prefixed to source identities in the cooked catalog.
    FString SourceIdentityPrefix;
    FString ProjectDirectory;
    FString OutputDirectory;
    FString DependencyFilePath;
    FString StampFilePath;
    TArray<EShaderCompilerBackend> Backends;
    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;
};

class Shaders_API FShaderProjectCooker final
{
public:
    static bool CookProject(
        const FShaderProjectCookDesc& Desc,
        FString* OutError = nullptr);
};
