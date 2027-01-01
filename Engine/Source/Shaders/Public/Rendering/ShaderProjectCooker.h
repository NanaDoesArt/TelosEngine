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
    // Package output root (the staged project directory) or cook output root.
    FString OutputDirectory;
    // Intermediate staging directory that receives the cooked shader catalog
    // and compiled shader artifacts. In packaging mode this directory is
    // merged into the packaged content archives and never staged loose.
    FString CookedShaderDirectory;
    FString DependencyFilePath;
    FString StampFilePath;
    TArray<EShaderCompilerBackend> Backends;
    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;

    // Packaging mode: cook into the intermediate directory, optionally merge
    // shared engine cooked shaders, and build immutable Content/ archives.
    bool bPackage = false;
    FString SourceContentDirectory;
    FString ProjectName;
    FString PackagePath = "/Project";
    // Shared cooked shader directory produced for the Engine project, merged
    // into every packaged runtime project that needs built-in engine shaders.
    FString EngineCookedShaderDirectory;
};

class Shaders_API FShaderProjectCooker final
{
public:
    static bool CookProject(
        const FShaderProjectCookDesc& Desc,
        FString* OutError = nullptr);
};
