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

enum class EShaderScalarType : uint8_t
{
    Unknown,
    Bool,
    Int,
    UInt,
    Float,
    Double
};

struct FShaderInterfaceVariable
{
    FString Name;
    FString Semantic;
    uint32_t SemanticIndex = 0;
    uint32_t Location = 0;
    EShaderScalarType ScalarType = EShaderScalarType::Unknown;
    uint8_t ComponentCount = 0;
    bool bSystemValue = false;
};

struct FShaderStageInterface
{
    TArray<FShaderInterfaceVariable> Inputs;
    TArray<FShaderInterfaceVariable> Outputs;
};

// Describes one engine-authored Slang entry point. The output is an intermediate
// representation consumed by the active RHI backend; no backend target is selected
// or exposed by this description.
struct FShaderCompileDesc
{
    FString SourcePath;
    FString EntryPoint;
    EShaderStage Stage = EShaderStage::Vertex;
    FString OutputPath;

    // Optional override. When empty, the engine resolves its checked-in BuildTools
    // distribution for the current host platform.
    FString SlangCompilerPath;
    FString WorkingDirectory;

    // Slang emits a portable intermediate source representation for the RHI.
    FString IntermediateTarget = "glsl";
    FString IntermediateProfile = "glsl_450";
    bool bColumnMajorMatrices = true;

    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;

    bool bKeepIntermediate = false;

    bool IsValid() const;
};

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
    // Compiles Slang entry points to the engine's intermediate shader source.
    // Backend-specific compilation is delegated to IRHIDevice.
    static bool CompileToIntermediate(
        const FShaderCompileDesc& Desc,
        FShaderStageInterface* OutInterface = nullptr);
    static bool CompileProgramToIntermediate(
        const FShaderCompileDesc& VertexDesc,
        const FShaderCompileDesc& FragmentDesc,
        FShaderStageInterface* OutVertexInterface = nullptr,
        FShaderStageInterface* OutFragmentInterface = nullptr);
};
