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

enum class EShaderParameterKind : uint8_t
{
    Uniform,
    UniformBuffer,
    Texture,
    Sampler,
    StorageTexture,
    StorageBuffer
};

enum class EShaderParameterValueType : uint8_t
{
    Scalar,
    Vector,
    Matrix,
    Texture,
    Sampler,
    Storage,
    Unknown
};

enum class EShaderParameterAccess : uint8_t
{
    None,
    ReadOnly,
    WriteOnly,
    ReadWrite
};

enum class EShaderResourceDimension : uint8_t
{
    Unknown,
    Texture1D,
    Texture2D,
    Texture2DArray,
    Texture2DMS,
    Texture2DMSArray,
    Texture3D,
    TextureCube,
    TextureCubeArray,
    TypedBuffer,
    StructuredBuffer,
    ByteAddressBuffer
};

// Register shifts applied when Slang assigns descriptor bindings for
// descriptor-based targets (SPIR-V). Register N of a class is emitted at
// binding N + shift; reflection reports BindingSlot = N.
struct FShaderBindingShifts
{
    uint32_t UniformBuffer = 0;
    uint32_t Texture = 0;
    uint32_t Sampler = 0;
    uint32_t Storage = 0;
    uint32_t DescriptorSet = 0;
};

// Reflected global shader parameter. Uniform members are reported as individual
// parameters (matching the binding names a renderer sets by name); textures,
// samplers, and storage resources retain their declared names and register slots.
struct FShaderStageParameter
{
    FString Name;
    FString TypeName;
    EShaderParameterKind Kind = EShaderParameterKind::Uniform;
    EShaderParameterValueType ValueType = EShaderParameterValueType::Unknown;
    EShaderScalarType ScalarType = EShaderScalarType::Unknown;
    uint8_t ComponentCount = 1;
    uint8_t RowCount = 1;
    uint8_t ColumnCount = 1;
    uint16_t ArrayCount = 1;
    uint32_t Offset = 0;
    uint32_t Size = 0;
    // Binding index reported by Slang reflection for the compile target,
    // including any FShaderBindingShifts.
    uint32_t BindingIndex = 0;
    // Canonical backend-independent resource slot: the register number
    // (BindingIndex minus the class shift). A texture and its sampler declared
    // as a pair (t0/s0) share a slot. For targets that report descriptor-table
    // slots instead of register classes (GLSL), slots are assigned by ordinal.
    uint32_t BindingSlot = 0;
    EShaderParameterAccess Access = EShaderParameterAccess::None;
    EShaderResourceDimension Dimension = EShaderResourceDimension::Unknown;
    bool bUsed = false;
};

struct FShaderStageReflection
{
    FShaderStageInterface Interface;
    TArray<FShaderStageParameter> Parameters;
    uint32_t ThreadGroupSize[3] = { 1, 1, 1 };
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

    // Slang target requested by the active RHI backend: intermediate source
    // ("glsl", "hlsl", "metal") or final bytecode ("spirv", "dxbc", "dxil").
    FString IntermediateTarget = "glsl";
    FString IntermediateProfile = "glsl_450";
    bool bColumnMajorMatrices = true;
    // Only applied to descriptor-based targets (SPIR-V).
    FShaderBindingShifts BindingShifts;

    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;

    bool bKeepIntermediate = false;

    bool IsValid() const;
};

struct FShaderProgramCompileDesc
{
    FShaderCompileDesc VertexShader;
    FShaderCompileDesc FragmentShader;
    FShaderCompileDesc ComputeShader;
    FString DebugName;

    bool IsCompute() const
    {
        return ComputeShader.Stage == EShaderStage::Compute
            && (ComputeShader.IsValid() || !ComputeShader.SourcePath.IsEmpty()
                || !ComputeShader.OutputPath.IsEmpty());
    }
};

struct FShaderComputeProgramCompileDesc
{
    FShaderCompileDesc ComputeShader;
    FString DebugName;
};

using FComputeShaderProgramCompileDesc = FShaderComputeProgramCompileDesc;

struct FShaderProgramBinary
{
    TArray<uint8_t> VertexShader;
    TArray<uint8_t> FragmentShader;
    TArray<uint8_t> ComputeShader;

    bool IsValid() const
    {
        return !ComputeShader.IsEmpty()
            || (!VertexShader.IsEmpty() && !FragmentShader.IsEmpty());
    }

    bool IsCompute() const
    {
        return !ComputeShader.IsEmpty();
    }
};

class Shaders_API FShaderCompiler
{
public:
    // Compiles Slang entry points to the engine's intermediate shader source.
    // Backend-specific compilation is delegated to IRHIDevice.
    static bool CompileToIntermediate(
        const FShaderCompileDesc& Desc,
        FShaderStageInterface* OutInterface = nullptr,
        FShaderStageReflection* OutReflection = nullptr);
    static bool CompileProgramToIntermediate(
        const FShaderCompileDesc& VertexDesc,
        const FShaderCompileDesc& FragmentDesc,
        FShaderStageInterface* OutVertexInterface = nullptr,
        FShaderStageInterface* OutFragmentInterface = nullptr,
        FShaderStageReflection* OutVertexReflection = nullptr,
        FShaderStageReflection* OutFragmentReflection = nullptr);

    // Compiles one compute entry point through the same Slang-to-intermediate
    // path. Compute entry points carry thread-group metadata in reflection.
    static bool CompileComputeToIntermediate(
        const FShaderCompileDesc& Desc,
        FShaderStageReflection* OutReflection = nullptr);
};
