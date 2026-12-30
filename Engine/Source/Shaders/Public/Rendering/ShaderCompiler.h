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

enum class EShaderCompilerBackend : uint8_t
{
    Vulkan,
    Direct3D11,
    Direct3D12,
    Metal,
    OpenGL,
    OpenGLES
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
    uint8_t RowCount = 1;
    uint8_t ColumnCount = 1;
    uint16_t ArrayCount = 1;
    bool bSystemValue = false;
};

struct FShaderStageInterface
{
    TArray<FShaderInterfaceVariable> Inputs;
    TArray<FShaderInterfaceVariable> Outputs;
};

struct FShaderEntryPointDesc
{
    FString Name;
    EShaderStage Stage = EShaderStage::Vertex;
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

// Engine-owned descriptor-space assignment follows HLSL register classes:
// b = constant buffers, t = all SRVs (textures and read-only buffers),
// s = samplers, and u = writable storage resources. Space 0 is reserved for
// constant buffers: graphics dynamic constant buffers are root descriptors
// there, while compute constant buffers form a descriptor set there (the two
// never coexist in one pipeline). Each other class gets a contiguous space so
// NRI/Vulkan can map spaces 1:1 without large gaps or colliding with root space.
namespace ShaderRegisterSpaces
{
    constexpr uint32_t UniformBuffer = 0;
    constexpr uint32_t Texture = 1;
    constexpr uint32_t Sampler = 2;
    constexpr uint32_t Storage = 3;
}

// While compiling descriptor-based targets, Slang needs one binding namespace
// so independently registered HLSL classes do not collide. Engine::Shaders
// shifts each class by a disjoint stride during compilation, then lowers the
// shifted bindings back into (RegisterSpace, binding) pairs in the target
// module and reflection.
constexpr uint32_t ShaderBindingClassStride = 1024;

struct FShaderBindingShifts
{
    uint32_t UniformBuffer = 0;
    uint32_t Texture = 0;
    uint32_t Sampler = 0;
    uint32_t Storage = 0;
};

inline FShaderBindingShifts MakeEngineBindingShifts()
{
    FShaderBindingShifts Shifts;
    Shifts.UniformBuffer = 0;
    Shifts.Texture = ShaderBindingClassStride;
    Shifts.Sampler = ShaderBindingClassStride * 2;
    Shifts.Storage = ShaderBindingClassStride * 3;
    return Shifts;
}

// Reflected global shader parameter. Uniform members are reported as individual
// parameters (matching the binding names a renderer sets by name); textures,
// samplers, and storage resources retain their declared names and register slots.
struct FShaderStageParameter
{
    FString Name;
    // Name of the containing cbuffer for uniform members (e.g. ViewParameters).
    FString BufferName;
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
    // Descriptor register space / descriptor set assigned by the engine binding
    // model (ShaderRegisterSpaces). Unused for plain uniform members, which
    // inherit their constant buffer's space and binding.
    uint32_t RegisterSpace = 0;
    // Binding number within RegisterSpace after the engine has lowered Slang's
    // compilation-only class shifts back to the original register number.
    uint32_t BindingIndex = 0;
    // Canonical backend-independent resource slot shared by a texture and its
    // sampler pair. For targets that report descriptor-table slots instead of
    // register classes (GLSL), slots are assigned by ordinal.
    uint32_t BindingSlot = 0;
    EShaderParameterAccess Access = EShaderParameterAccess::None;
    EShaderResourceDimension Dimension = EShaderResourceDimension::Unknown;
    // Byte stride of one structured-buffer element, as reported/derived from
    // Slang's reflected element layout. Zero means the layout is unavailable.
    uint32_t ElementStride = 0;
    bool bUsed = false;
};

struct FShaderStageReflection
{
    FShaderStageInterface Interface;
    TArray<FShaderStageParameter> Parameters;
    // Source and imported module paths reported by Slang's depfile. Consumers
    // use these to invalidate persistent stage artifacts when includes change.
    TArray<FString> Dependencies;
    uint32_t ThreadGroupSize[3] = { 1, 1, 1 };
};

// Describes one engine-authored Slang entry point. Engine::Shaders selects the
// target and produces the final source or bytecode consumed by RHI. RHI never
// chooses a shader compiler target or recompiles this output.
struct FShaderCompileDesc
{
    FString SourcePath;
    FString EntryPoint;
    EShaderStage Stage = EShaderStage::Vertex;
    FString OutputPath;
    // Optional explicit sidecar paths used by cooked shader catalogs.
    FString ReflectionPath;
    FString DependencyFilePath;
    // Optional preloaded cooked artifacts (used by packaged content where
    // shader binaries and reflection live inside immutable .tpak archives).
    // When non-empty these bytes take precedence over OutputPath/ReflectionPath.
    TArray<uint8_t> BinaryBytes;
    TArray<uint8_t> ReflectionBytes;

    // Optional override. When empty, the engine resolves its checked-in BuildTools
    // distribution for the current host platform.
    FString SlangCompilerPath;
    FString WorkingDirectory;

    // Slang target selected by Engine::Shaders for the active graphics API.
    FString Target = "glsl";
    FString Profile = "glsl_450";
    bool bColumnMajorMatrices = false;
    // Only applied to descriptor-based targets (SPIR-V).
    FShaderBindingShifts BindingShifts;

    TArray<FString> IncludeDirectories;
    TArray<FString> Definitions;

    // Preserve the generated target output for inspection after program creation.
    bool bKeepIntermediate = false;
    // Build tools can retain the reflection and dependency sidecars next to cooked output.
    bool bKeepReflectionJson = false;
    bool bKeepDependencyFile = false;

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
    // Applies the engine's canonical Slang target, profile, matrix convention,
    // and resource-binding shifts for a graphics backend.
    static bool ConfigureCompileTarget(
        EShaderCompilerBackend Backend,
        FShaderCompileDesc& InOutDesc);

    // Discovers every [shader(...)] entry point declared by one Slang source file.
    // The Slang compiler performs language parsing; Engine::Shaders interprets
    // its reflection so cooker and runtime use identical source discovery.
    static bool DiscoverEntryPoints(
        const FShaderCompileDesc& SourceDesc,
        TArray<FShaderEntryPointDesc>& OutEntryPoints,
        TArray<FString>* OutDependencies = nullptr);

    // Compiles Slang entry points directly to the selected target representation.
    // RHI consumes the resulting format-tagged code without a second compile step.
    static bool CompileToTarget(
        const FShaderCompileDesc& Desc,
        FShaderStageInterface* OutInterface = nullptr,
        FShaderStageReflection* OutReflection = nullptr);
    static bool CompileProgramToTarget(
        const FShaderCompileDesc& VertexDesc,
        const FShaderCompileDesc& FragmentDesc,
        FShaderStageInterface* OutVertexInterface = nullptr,
        FShaderStageInterface* OutFragmentInterface = nullptr,
        FShaderStageReflection* OutVertexReflection = nullptr,
        FShaderStageReflection* OutFragmentReflection = nullptr);

    // Compiles one compute entry point to the selected target. Compute entry
    // points carry thread-group metadata in reflection.
    static bool CompileComputeToTarget(
        const FShaderCompileDesc& Desc,
        FShaderStageReflection* OutReflection = nullptr);

    // Loads a stage that was previously produced by CompileToTarget/CookProject.
    // No compiler process is launched; the existing binary and Slang reflection
    // sidecar are validated and reconstructed into the same runtime metadata.
    static bool LoadCompiledStage(
        const FString& OutputPath,
        const FString& ReflectionPath,
        const FString& DependencyFilePath,
        EShaderStage Stage,
        const FString& EntryPoint,
        const FShaderBindingShifts& BindingShifts,
        FShaderStageInterface* OutInterface,
        FShaderStageReflection* OutReflection);
    // In-memory variant used when cooked artifacts are supplied directly
    // (for example preloaded from a packaged content archive).
    static bool LoadCompiledStage(
        const TArray<uint8_t>& BinaryBytes,
        const TArray<uint8_t>& ReflectionBytes,
        const FString& DependencyFilePath,
        EShaderStage Stage,
        const FString& EntryPoint,
        const FShaderBindingShifts& BindingShifts,
        FShaderStageInterface* OutInterface,
        FShaderStageReflection* OutReflection);
};
