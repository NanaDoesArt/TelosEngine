#pragma once

#include "ShadersAPI.h"
#include "Containers/Array.h"
#include "Containers/String.h"

enum class EShaderStage : uint8_t
{
    Vertex,
    Fragment,
    Compute
};

// Describes one entry point compiled from engine-authored Slang source into a
// BGFX shader binary. Tool paths are supplied by the engine's build/tool
// environment; callers do not construct command lines or know compiler flags.
struct FShaderCompileDesc
{
    FString SourcePath;
    FString EntryPoint;
    EShaderStage Stage = EShaderStage::Vertex;
    FString OutputPath;
    // Slang reflection sidecar. When empty, the compiler writes <OutputPath>.reflection.json.
    FString ReflectionOutputPath;

    // Optional overrides. When empty, FShaderCompiler resolves the checked-in
    // BuildTools distribution for the current host platform.
    FString SlangCompilerPath;
    FString BGFXShaderCompilerPath;
    FString WorkingDirectory;

    // Slang emits GLSL as the interchange language. BGFX shaderc then packages
    // that GLSL into its backend-specific shader binary.
    FString SlangProfile = "glsl_450";
    FString BGFXPlatform;
    FString BGFXProfile;
    // Optional BGFX varying definition generated from the shader interface/layout.
    FString BGFXVaryingDefinitionPath;

    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;

    bool bKeepIntermediate = false;

    bool IsValid() const;
};

// Describes the two Slang entry points that make up one graphics program.
// The Engine owns compilation, binary loading, and creation of the RenderCore
// resource; callers provide shader source/entry-point descriptions only.
struct FShaderProgramCompileDesc
{
    FShaderCompileDesc VertexShader;
    FShaderCompileDesc FragmentShader;
    FString DebugName;
};

struct FShaderProgramBinary
{
    TArray<uint8_t> VertexShader;
    TArray<uint8_t> FragmentShader;

    bool IsValid() const
    {
        return !VertexShader.IsEmpty() && !FragmentShader.IsEmpty();
    }
};

class Shaders_API FShaderCompiler
{
public:
    // Compiles a single entry point to a BGFX shader binary. The intermediate
    // GLSL file is an implementation detail and is removed unless requested.
    static bool CompileToBGFXBinary(const FShaderCompileDesc& Desc);

    // Compiles a linked vertex/fragment program as two BGFX shader binaries.
    // Both descriptions must target the same BGFX platform and profile.
    static bool CompileProgramToBGFXBinaries(
        const FShaderCompileDesc& VertexDesc,
        const FShaderCompileDesc& FragmentDesc);

    // Loads a previously compiled pair and validates the BGFX stage signatures.
    // The resulting byte arrays can be passed to FRHIShaderProgramDesc.
    static bool LoadProgramBinary(
        const FString& VertexPath,
        const FString& FragmentPath,
        FShaderProgramBinary& OutBinary);
};
