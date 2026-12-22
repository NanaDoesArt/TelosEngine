#include "Rendering/ShaderProgramBuilder.h"
#include "Misc/FileSystem.h"

#include "Core.h"

#include <algorithm>
#include <limits>
#include <system_error>
#include <cstring>
#include <exception>
#include <utility>
#include <vector>
#include <spirv_cross.hpp>
#include <spirv_glsl.hpp>

namespace
{
    bool SemanticEquals(const FString& Semantic, const char* Expected)
    {
        const char* Actual = Semantic.CStr();
        if (!Actual || !Expected)
            return false;
        while (*Actual && *Expected)
        {
            char A = *Actual++;
            char B = *Expected++;
            if (A >= 'a' && A <= 'z')
                A = static_cast<char>(A - 'a' + 'A');
            if (A != B)
                return false;
        }
        return *Actual == '\0' && *Expected == '\0';
    }

    bool TryMapVertexElement(const FString& Semantic, uint32_t SemanticIndex,
        ERenderVertexElement& OutElement)
    {
        if (SemanticEquals(Semantic, "POSITION"))
        {
            OutElement = ERenderVertexElement::Position;
            return true;
        }
        if (SemanticEquals(Semantic, "NORMAL"))
        {
            OutElement = ERenderVertexElement::Normal;
            return true;
        }
        if (SemanticEquals(Semantic, "TANGENT"))
        {
            OutElement = ERenderVertexElement::Tangent;
            return true;
        }
        if (SemanticEquals(Semantic, "BINORMAL") || SemanticEquals(Semantic, "BITANGENT"))
        {
            OutElement = ERenderVertexElement::Bitangent;
            return true;
        }
        if (SemanticEquals(Semantic, "TEXCOORD"))
        {
            if (SemanticIndex == 0) { OutElement = ERenderVertexElement::TexCoord0; return true; }
            if (SemanticIndex == 1) { OutElement = ERenderVertexElement::TexCoord1; return true; }
            return false;
        }
        if (SemanticEquals(Semantic, "COLOR"))
        {
            if (SemanticIndex == 0) { OutElement = ERenderVertexElement::Color0; return true; }
            return false;
        }
        if (SemanticEquals(Semantic, "BLENDINDICES"))
        {
            OutElement = ERenderVertexElement::BlendIndices;
            return true;
        }
        if (SemanticEquals(Semantic, "BLENDWEIGHT") || SemanticEquals(Semantic, "BLENDWEIGHTS"))
        {
            OutElement = ERenderVertexElement::BlendWeights;
            return true;
        }
        return false;
    }

    ERHIShaderStage ToRHIStage(EShaderStage Stage)
    {
        switch (Stage)
        {
        case EShaderStage::Vertex: return ERHIShaderStage::Vertex;
        case EShaderStage::Fragment: return ERHIShaderStage::Fragment;
        case EShaderStage::Compute: return ERHIShaderStage::Compute;
        default: return ERHIShaderStage::Vertex;
        }
    }

    bool AreStageInterfacesCompatible(
    const FShaderStageInterface& Vertex,
    const FShaderStageInterface& Fragment,
    const FString& DebugName)
    {
        bool bCompatible = true;
        for (const FShaderInterfaceVariable& Input : Fragment.Inputs)
        {
            if (Input.bSystemValue) continue;

            const FShaderInterfaceVariable* Match = nullptr;
            for (const FShaderInterfaceVariable& Output : Vertex.Outputs)
            {
                if (!Output.bSystemValue
                    && Output.Semantic == Input.Semantic
                    && Output.SemanticIndex == Input.SemanticIndex)
                {
                    Match = &Output;
                    break;
                }
            }

            if (!Match)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] '{}': pixel input {}{} is not written by the vertex shader.",
                    DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex);
                bCompatible = false;
                continue;
            }

            // Vulkan links stages by location, so it has to match too.
            if (Match->Location != Input.Location)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] '{}': {}{} is at location {} in the vertex shader but {} "
                    "in the pixel shader. Declare the fields in the same order.",
                    DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex,
                    Match->Location, Input.Location);
                bCompatible = false;
            }

            if (Match->ScalarType != Input.ScalarType
                || Match->ComponentCount != Input.ComponentCount)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] '{}': {}{} has a different type in each stage.",
                    DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex);
                bCompatible = false;
            }
        }
        return bCompatible;
    }

    ERenderShaderParameterKind ToRenderParameterKind(EShaderParameterKind Kind)
    {
        switch (Kind)
        {
        case EShaderParameterKind::Uniform: return ERenderShaderParameterKind::Uniform;
        case EShaderParameterKind::UniformBuffer: return ERenderShaderParameterKind::UniformBuffer;
        case EShaderParameterKind::Texture: return ERenderShaderParameterKind::Texture;
        case EShaderParameterKind::Sampler: return ERenderShaderParameterKind::Sampler;
        case EShaderParameterKind::StorageTexture: return ERenderShaderParameterKind::StorageTexture;
        case EShaderParameterKind::StorageBuffer: return ERenderShaderParameterKind::StorageBuffer;
        default: return ERenderShaderParameterKind::Uniform;
        }
    }

    ERenderShaderParameterValueType ToRenderParameterValueType(EShaderParameterValueType Type)
    {
        switch (Type)
        {
        case EShaderParameterValueType::Scalar: return ERenderShaderParameterValueType::Scalar;
        case EShaderParameterValueType::Vector: return ERenderShaderParameterValueType::Vector;
        case EShaderParameterValueType::Matrix: return ERenderShaderParameterValueType::Matrix;
        case EShaderParameterValueType::Texture: return ERenderShaderParameterValueType::Texture;
        case EShaderParameterValueType::Sampler: return ERenderShaderParameterValueType::Sampler;
        case EShaderParameterValueType::Storage: return ERenderShaderParameterValueType::Storage;
        default: return ERenderShaderParameterValueType::Unknown;
        }
    }

    ERenderShaderParameterAccess ToRenderParameterAccess(EShaderParameterAccess Access)
    {
        switch (Access)
        {
        case EShaderParameterAccess::ReadOnly: return ERenderShaderParameterAccess::ReadOnly;
        case EShaderParameterAccess::WriteOnly: return ERenderShaderParameterAccess::WriteOnly;
        case EShaderParameterAccess::ReadWrite: return ERenderShaderParameterAccess::ReadWrite;
        default: return ERenderShaderParameterAccess::None;
        }
    }

    ERenderShaderScalarType ToRenderScalarType(EShaderScalarType Type)
    {
        switch (Type)
        {
        case EShaderScalarType::Bool: return ERenderShaderScalarType::Bool;
        case EShaderScalarType::Int: return ERenderShaderScalarType::Int;
        case EShaderScalarType::UInt: return ERenderShaderScalarType::UInt;
        case EShaderScalarType::Float: return ERenderShaderScalarType::Float;
        case EShaderScalarType::Double: return ERenderShaderScalarType::Double;
        default: return ERenderShaderScalarType::Unknown;
        }
    }

    ERenderShaderResourceDimension ToRenderResourceDimension(EShaderResourceDimension Dimension)
    {
        switch (Dimension)
        {
        case EShaderResourceDimension::Texture1D: return ERenderShaderResourceDimension::Texture1D;
        case EShaderResourceDimension::Texture2D: return ERenderShaderResourceDimension::Texture2D;
        case EShaderResourceDimension::Texture2DArray: return ERenderShaderResourceDimension::Texture2DArray;
        case EShaderResourceDimension::Texture2DMS: return ERenderShaderResourceDimension::Texture2DMS;
        case EShaderResourceDimension::Texture2DMSArray: return ERenderShaderResourceDimension::Texture2DMSArray;
        case EShaderResourceDimension::Texture3D: return ERenderShaderResourceDimension::Texture3D;
        case EShaderResourceDimension::TextureCube: return ERenderShaderResourceDimension::TextureCube;
        case EShaderResourceDimension::TextureCubeArray: return ERenderShaderResourceDimension::TextureCubeArray;
        case EShaderResourceDimension::TypedBuffer: return ERenderShaderResourceDimension::TypedBuffer;
        case EShaderResourceDimension::StructuredBuffer: return ERenderShaderResourceDimension::StructuredBuffer;
        case EShaderResourceDimension::ByteAddressBuffer: return ERenderShaderResourceDimension::ByteAddressBuffer;
        default: return ERenderShaderResourceDimension::Unknown;
        }
    }

    bool AreParametersCompatible(
        const FShaderProgramParameter& A,
        const FShaderProgramParameter& B)
    {
        return A.Name == B.Name
            && A.BufferName == B.BufferName
            && A.TypeName == B.TypeName
            && A.Kind == B.Kind
            && A.ValueType == B.ValueType
            && A.ScalarType == B.ScalarType
            && A.ComponentCount == B.ComponentCount
            && A.RowCount == B.RowCount
            && A.ColumnCount == B.ColumnCount
            && A.ArrayCount == B.ArrayCount
            && A.Offset == B.Offset
            && A.Size == B.Size
            && A.RegisterSpace == B.RegisterSpace
            && A.BindingIndex == B.BindingIndex
            && A.BindingSlot == B.BindingSlot
            && A.Access == B.Access
            && A.Dimension == B.Dimension
            && A.ElementStride == B.ElementStride;
    }

    bool MergeStageParameters(
        const FShaderStageReflection& StageReflection,
        ERHIShaderStage Stage,
        TArray<FShaderProgramParameter>& InOutParameters)
    {
        struct FBindingSlotMapping
        {
            uint32_t StageSlot = 0;
            uint32_t ProgramSlot = 0;
        };

        // Reflection assigns sampled texture/sampler pair slots independently
        // for each compiled stage. Those ordinals are only stage-local: two
        // unrelated pairs in the vertex and fragment stages can both be slot 0.
        // RenderCore uses BindingSlot to bind each pair as a unit, so remap each
        // stage's local slots into one program-wide namespace while preserving
        // shared resources that have already been merged by parameter name.
        std::vector<FBindingSlotMapping> BindingSlotMappings;
        uint32_t NextProgramBindingSlot = 0;
        for (const FShaderProgramParameter& Parameter : InOutParameters)
        {
            if (Parameter.Kind == ERenderShaderParameterKind::Texture
                || Parameter.Kind == ERenderShaderParameterKind::Sampler)
            {
                NextProgramBindingSlot = std::max(
                    NextProgramBindingSlot, Parameter.BindingSlot + 1);
            }
        }

        const uint8_t StageMask = RHIShaderStageBit(Stage);
        for (const FShaderStageParameter& Source : StageReflection.Parameters)
        {
            if (Source.Name.IsEmpty())
                continue;

            FShaderProgramParameter Candidate;
            Candidate.Name = Source.Name;
            Candidate.BufferName = Source.BufferName;
            Candidate.TypeName = Source.TypeName;
            Candidate.Kind = ToRenderParameterKind(Source.Kind);
            Candidate.ValueType = ToRenderParameterValueType(Source.ValueType);
            Candidate.ScalarType = ToRenderScalarType(Source.ScalarType);
            Candidate.ComponentCount = Source.ComponentCount;
            Candidate.RowCount = Source.RowCount;
            Candidate.ColumnCount = Source.ColumnCount;
            Candidate.ArrayCount = Source.ArrayCount;
            Candidate.Offset = Source.Offset;
            Candidate.Size = Source.Size;
            Candidate.RegisterSpace = Source.RegisterSpace;
            Candidate.BindingIndex = Source.BindingIndex;
            Candidate.BindingSlot = Source.BindingSlot;
            Candidate.Access = ToRenderParameterAccess(Source.Access);
            Candidate.Dimension = ToRenderResourceDimension(Source.Dimension);
            Candidate.ElementStride = Source.ElementStride;
            Candidate.StageMask = StageMask;
            Candidate.bUsed = Source.bUsed;

            FShaderProgramParameter* Existing = nullptr;
            for (FShaderProgramParameter& Parameter : InOutParameters)
            {
                if (Parameter.Name == Candidate.Name)
                {
                    Existing = &Parameter;
                    break;
                }
            }

            if (Candidate.Kind == ERenderShaderParameterKind::Texture
                || Candidate.Kind == ERenderShaderParameterKind::Sampler)
            {
                uint32_t ProgramSlot = Existing
                    ? Existing->BindingSlot : std::numeric_limits<uint32_t>::max();
                bool bMappedStageSlot = false;
                for (const FBindingSlotMapping& Mapping : BindingSlotMappings)
                {
                    if (Mapping.StageSlot != Source.BindingSlot)
                        continue;
                    bMappedStageSlot = true;
                    if (ProgramSlot == std::numeric_limits<uint32_t>::max())
                        ProgramSlot = Mapping.ProgramSlot;
                    else if (ProgramSlot != Mapping.ProgramSlot)
                        return false;
                    break;
                }

                if (!bMappedStageSlot)
                {
                    if (ProgramSlot == std::numeric_limits<uint32_t>::max())
                        ProgramSlot = NextProgramBindingSlot++;
                    BindingSlotMappings.push_back({ Source.BindingSlot, ProgramSlot });
                }

                Candidate.BindingSlot = ProgramSlot;
            }

            if (!Existing)
            {
                InOutParameters.Add(Candidate);
                continue;
            }

            if (!AreParametersCompatible(*Existing, Candidate))
            {
                return false;
            }

            Existing->StageMask |= StageMask;
            Existing->bUsed = Existing->bUsed || Candidate.bUsed;
        }
        return true;
    }

    bool ValidateProgramCapabilities(
        const FRenderDevice& Device,
        const TArray<FShaderProgramParameter>& Parameters,
        bool bCompute)
    {
        const FRHIDeviceCapabilities Capabilities = Device.GetCapabilities();
        if (!Capabilities.bIsKnown)
            return true;
        if (bCompute && !Capabilities.bComputeShaders)
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] The selected graphics device does not support compute shaders.");
            return false;
        }

        for (const FShaderProgramParameter& Parameter : Parameters)
        {
            if (!Parameter.bUsed)
                continue;
            if (Parameter.Kind == ERenderShaderParameterKind::UniformBuffer
                && !Capabilities.bUniformBuffers)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Shader '{}' requires uniform buffers, which the selected device does not support.",
                    Parameter.Name.CStr());
                return false;
            }
            if (Parameter.Kind == ERenderShaderParameterKind::StorageBuffer
                && !Capabilities.bStorageBuffers)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Shader '{}' requires storage buffers, which the selected device does not support.",
                    Parameter.Name.CStr());
                return false;
            }
            if (Parameter.Kind == ERenderShaderParameterKind::StorageTexture
                && !Capabilities.bStorageTextures)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Shader '{}' requires storage textures, which the selected device does not support.",
                    Parameter.Name.CStr());
                return false;
            }
            if (Parameter.Dimension == ERenderShaderResourceDimension::Texture2DArray
                && !Capabilities.bTextureArrays)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Shader '{}' requires texture arrays, which the selected device does not support.",
                    Parameter.Name.CStr());
                return false;
            }
            if (Parameter.Dimension == ERenderShaderResourceDimension::Texture3D
                && !Capabilities.bTexture3D)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Shader '{}' requires 3D textures, which the selected device does not support.",
                    Parameter.Name.CStr());
                return false;
            }
        }
        return true;
    }

    struct FShaderOutputCleanup
    {
        const FShaderCompileDesc& Vertex;
        const FShaderCompileDesc& Fragment;

        ~FShaderOutputCleanup()
        {
            if (!Vertex.bKeepIntermediate && !Vertex.OutputPath.IsEmpty())
                FFileSystem::RemoveFile(Vertex.OutputPath);
            if (!Fragment.bKeepIntermediate && !Fragment.OutputPath.IsEmpty())
                FFileSystem::RemoveFile(Fragment.OutputPath);
        }
    };

    struct FComputeShaderOutputCleanup
    {
        const FShaderCompileDesc& Compute;

        ~FComputeShaderOutputCleanup()
        {
            if (!Compute.bKeepIntermediate && !Compute.OutputPath.IsEmpty())
            {
                FFileSystem::RemoveFile(Compute.OutputPath);
            }
        }
    };

    struct FShaderTargetInfo
    {
        const char* Target = nullptr;
        const char* Profile = nullptr;
        ERHIShaderBinaryFormat Format = ERHIShaderBinaryFormat::Unknown;
    };

    bool ResolveShaderTarget(ERenderGraphicsAPI GraphicsAPI, FShaderTargetInfo& OutTarget)
    {
        switch (GraphicsAPI)
        {
        case ERenderGraphicsAPI::Vulkan:
            OutTarget = { "spirv", "glsl_450", ERHIShaderBinaryFormat::SPIRV };
            return true;
        case ERenderGraphicsAPI::Direct3D11:
            OutTarget = { "dxbc", "sm_5_0", ERHIShaderBinaryFormat::DXBC };
            return true;
        case ERenderGraphicsAPI::Direct3D12:
            OutTarget = { "dxil", "sm_6_0", ERHIShaderBinaryFormat::DXIL };
            return true;
        case ERenderGraphicsAPI::Metal:
            // Slang's Metal target selects the platform language version itself.
            OutTarget = { "metal", "", ERHIShaderBinaryFormat::MSL };
            return true;
        case ERenderGraphicsAPI::OpenGL:
            // Slang emits SPIR-V first. SPIRV-Cross then lowers the module to
            // the OpenGL 3.3 GLSL profile and removes Vulkan-only semantics.
            OutTarget = { "spirv", "glsl_450", ERHIShaderBinaryFormat::SPIRV };
            return true;
        case ERenderGraphicsAPI::OpenGLES:
            TELOS_LOG(LogCore, Error,
                "[Shaders] Slang does not emit GLSL ES. OpenGLES needs an ESSL translation path.");
            return false;
        case ERenderGraphicsAPI::Default:
        default:
            TELOS_LOG(LogCore, Error,
                "[Shaders] Cannot select a shader target without a concrete graphics API.");
            return false;
        }
    }

    bool ApplyCompilerTarget(
        ERenderGraphicsAPI GraphicsAPI,
        FShaderCompileDesc& CompileDesc,
        ERHIShaderBinaryFormat& OutFormat)
    {
        FShaderTargetInfo Target;
        if (!ResolveShaderTarget(GraphicsAPI, Target))
            return false;

        CompileDesc.Target = Target.Target;
        CompileDesc.Profile = Target.Profile;
        // FMatrix4x4f uploads row-major, row-vector transforms directly. Compile
        // shaders with the matching layout so shader math sees the uploaded matrix.
        CompileDesc.bColumnMajorMatrices = false;

        // Slang compiles HLSL register classes (b/t/s/u) in one binding
        // namespace for descriptor-based targets. Shift each class into a
        // disjoint range so classes never collide before Engine::Shaders lowers
        // them into separate register spaces/descriptor sets.
        CompileDesc.BindingShifts = {};
        if (CompileDesc.Target == "spirv")
            CompileDesc.BindingShifts = MakeEngineBindingShifts();
        OutFormat = Target.Format;
        return true;
    }

    bool ReadCompiledShader(const FString& OutputPath, TArray<uint8_t>& OutBinary)
    {
        if (OutputPath.IsEmpty())
            return false;

        if (!FFileSystem::ReadFile(
                OutputPath, OutBinary,
                static_cast<uint64_t>(TArray<uint8_t>::MaxSize)))
            return false;
        return !OutBinary.IsEmpty();
    }

    bool LowerSpirvToOpenGL(
        ERenderGraphicsAPI GraphicsAPI,
        EShaderStage Stage,
        const FString& EntryPoint,
        TArray<uint8_t>& InOutBinary,
        ERHIShaderBinaryFormat& InOutFormat,
        TArray<FShaderCombinedSampler>& OutCombinedSamplers)
    {
        if (GraphicsAPI != ERenderGraphicsAPI::OpenGL)
            return true;
        if (InOutFormat != ERHIShaderBinaryFormat::SPIRV
            || InOutBinary.IsEmpty()
            || (static_cast<uint64_t>(InOutBinary.Num()) % sizeof(uint32_t)) != 0)
        {
            TELOS_LOG(LogCore, Error, "[Shaders] OpenGL lowering received invalid SPIR-V output.");
            return false;
        }

        try
        {
            std::vector<uint32_t> Words(
                static_cast<std::size_t>(InOutBinary.Num()) / sizeof(uint32_t));
            std::memcpy(Words.data(), InOutBinary.GetData(),
                static_cast<std::size_t>(InOutBinary.Num()));
            if (Words.empty() || Words.front() != 0x07230203u)
            {
                TELOS_LOG(LogCore, Error, "[Shaders] OpenGL lowering received a malformed SPIR-V module.");
                return false;
            }

            spirv_cross::CompilerGLSL Compiler(std::move(Words));
            spv::ExecutionModel Model = spv::ExecutionModelVertex;
            switch (Stage)
            {
            case EShaderStage::Vertex: Model = spv::ExecutionModelVertex; break;
            case EShaderStage::Fragment: Model = spv::ExecutionModelFragment; break;
            case EShaderStage::Compute: Model = spv::ExecutionModelGLCompute; break;
            }

            bool bFoundEntryPoint = false;
            for (const auto& Candidate : Compiler.get_entry_points_and_stages())
            {
                if (Candidate.name == EntryPoint.CStr() && Candidate.execution_model == Model)
                {
                    Compiler.set_entry_point(Candidate.name, Candidate.execution_model);
                    bFoundEntryPoint = true;
                    break;
                }
            }
            if (!bFoundEntryPoint)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] SPIR-V does not contain requested {} entry point '{}'.",
                    static_cast<uint32_t>(Stage), EntryPoint.CStr());
                return false;
            }

            Compiler.build_combined_image_samplers();
            for (const auto& Remap : Compiler.get_combined_image_samplers())
            {
                const std::string TextureName = Compiler.get_name(Remap.image_id);
                const std::string SamplerName = Compiler.get_name(Remap.sampler_id);
                const std::string CombinedName = "SPIRV_Cross_Combined_"
                    + TextureName + "_" + SamplerName;
                Compiler.set_name(Remap.combined_id, CombinedName);
                OutCombinedSamplers.Add(FShaderCombinedSampler{
                    FString(TextureName.c_str()),
                    FString(SamplerName.c_str()),
                    FString(CombinedName.c_str())
                });
            }

            spirv_cross::CompilerGLSL::Options Options;
            // Graphics uses the OpenGL 3.3 baseline; compute requires 4.3.
            // The RHI must still capability-gate compute before module creation.
            Options.version = Stage == EShaderStage::Compute ? 430 : 330;
            Options.es = false;
            Options.enable_420pack_extension = false;
            Compiler.set_common_options(Options);
            const std::string Source = Compiler.compile();
            if (Source.empty()
                || Source.size() > static_cast<std::size_t>(std::numeric_limits<int32_t>::max()))
                return false;

            InOutBinary.SetNum(static_cast<int32_t>(Source.size()));
            std::memcpy(InOutBinary.GetData(), Source.data(), Source.size());
            InOutFormat = ERHIShaderBinaryFormat::GLSL;
            return true;
        }
        catch (const std::exception& Exception)
        {
            TELOS_LOG(LogCore, Error, "[Shaders] SPIR-V to OpenGL GLSL lowering failed: {}", Exception.what());
            return false;
        }
        catch (...)
        {
            TELOS_LOG(LogCore, Error, "[Shaders] SPIR-V to OpenGL GLSL lowering failed.");
            return false;
        }
    }

    bool CompileComputeProgram(
        FRenderDevice& Device,
        const FShaderProgramCompileDesc& Desc,
        FShaderProgram& OutProgram)
    {
        if (Desc.ComputeShader.Stage != EShaderStage::Compute
            || !Desc.ComputeShader.IsValid())
        {
            return false;
        }

        FShaderProgramCompileDesc EffectiveDesc = Desc;
        ERHIShaderBinaryFormat ShaderFormat = ERHIShaderBinaryFormat::Unknown;
        if (!ApplyCompilerTarget(
            Device.GetGraphicsAPI(), EffectiveDesc.ComputeShader, ShaderFormat))
        {
            return false;
        }
        FComputeShaderOutputCleanup Cleanup{ EffectiveDesc.ComputeShader };

        FShaderStageReflection Reflection;
        if (!FShaderCompiler::CompileComputeToTarget(EffectiveDesc.ComputeShader, &Reflection))
            return false;

        TArray<FShaderProgramParameter> ProgramParameters;
        if (!MergeStageParameters(Reflection, ERHIShaderStage::Compute, ProgramParameters))
            return false;
        if (!ValidateProgramCapabilities(Device, ProgramParameters, true))
            return false;

        TArray<uint8_t> ComputeBinary;
        if (!ReadCompiledShader(EffectiveDesc.ComputeShader.OutputPath, ComputeBinary))
            return false;
        TArray<FShaderCombinedSampler> CombinedSamplers;
        if (!LowerSpirvToOpenGL(
                Device.GetGraphicsAPI(), EShaderStage::Compute,
                EffectiveDesc.ComputeShader.EntryPoint, ComputeBinary, ShaderFormat,
                CombinedSamplers))
            return false;

        FRHIShaderModuleDesc RHIDesc;
        RHIDesc.Stage = ERHIShaderStage::Compute;
        RHIDesc.Format = ShaderFormat;
        RHIDesc.Code = ComputeBinary.GetData();
        RHIDesc.CodeSize = static_cast<uint64_t>(ComputeBinary.Num());
        RHIDesc.EntryPoint = Device.GetGraphicsAPI() == ERenderGraphicsAPI::OpenGL
            ? "main" : EffectiveDesc.ComputeShader.EntryPoint.CStr();
        RHIDesc.DebugName = EffectiveDesc.DebugName.IsEmpty()
            ? nullptr : EffectiveDesc.DebugName.CStr();

        FShaderProgram CreatedProgram;
        if (!CreatedProgram.Create(
                Device, RHIDesc, Reflection.ThreadGroupSize,
                ProgramParameters, CombinedSamplers))
            return false;
        CreatedProgram.SetSourceDependencies(Reflection.Dependencies);

        OutProgram = eastl::move(CreatedProgram);
        return true;
    }
}

bool FShaderProgramBuilder::CompileAndCreate(
    FRenderDevice& Device,
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    if (Desc.IsCompute())
        return CompileComputeProgram(Device, Desc, OutProgram);

    if (!Desc.VertexShader.IsValid()
        || !Desc.FragmentShader.IsValid()
        || Desc.VertexShader.Stage != EShaderStage::Vertex
        || Desc.FragmentShader.Stage != EShaderStage::Fragment
        || Desc.VertexShader.OutputPath == Desc.FragmentShader.OutputPath)
    {
        return false;
    }

    FShaderProgramCompileDesc EffectiveDesc = Desc;
    ERHIShaderBinaryFormat ShaderFormat = ERHIShaderBinaryFormat::Unknown;
    if (!ApplyCompilerTarget(
            Device.GetGraphicsAPI(), EffectiveDesc.VertexShader, ShaderFormat))
    {
        return false;
    }
    ERHIShaderBinaryFormat FragmentShaderFormat = ERHIShaderBinaryFormat::Unknown;
    if (!ApplyCompilerTarget(
            Device.GetGraphicsAPI(), EffectiveDesc.FragmentShader, FragmentShaderFormat)
        || FragmentShaderFormat != ShaderFormat)
    {
        return false;
    }

    FShaderStageInterface VertexInterface;
    FShaderStageInterface FragmentInterface;
    FShaderStageReflection VertexReflection;
    FShaderStageReflection FragmentReflection;
    FShaderOutputCleanup Cleanup{EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader};
    if (!FShaderCompiler::CompileProgramToTarget(
        EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader,
        &VertexInterface, &FragmentInterface,
        &VertexReflection, &FragmentReflection))
    {
        return false;
    }

    TArray<FShaderProgramParameter> ProgramParameters;
    if (!MergeStageParameters(VertexReflection, ERHIShaderStage::Vertex, ProgramParameters)
        || !MergeStageParameters(FragmentReflection, ERHIShaderStage::Fragment, ProgramParameters))
    {
        return false;
    }
    if (!ValidateProgramCapabilities(Device, ProgramParameters, false))
        return false;

    if (!AreStageInterfacesCompatible(VertexInterface, FragmentInterface, Desc.DebugName))
    {
        return false;
    }

    TArray<FShaderVertexInput> VertexInputs;
    for (const FShaderInterfaceVariable& Input : VertexInterface.Inputs)
    {
        if (Input.bSystemValue)
            continue;
        ERenderVertexElement Element = ERenderVertexElement::Position;
        if (!TryMapVertexElement(Input.Semantic, Input.SemanticIndex, Element))
            continue;
        FShaderVertexInput Entry;
        Entry.Element = Element;
        Entry.Location = Input.Location;
        VertexInputs.Add(Entry);
    }

    TArray<uint8_t> VertexBinary;
    TArray<uint8_t> FragmentBinary;
    if (!ReadCompiledShader(EffectiveDesc.VertexShader.OutputPath, VertexBinary)
        || !ReadCompiledShader(EffectiveDesc.FragmentShader.OutputPath, FragmentBinary))
    {
        return false;
    }

    TArray<FShaderCombinedSampler> CombinedSamplers;
    if (!LowerSpirvToOpenGL(
            Device.GetGraphicsAPI(), EShaderStage::Vertex,
            EffectiveDesc.VertexShader.EntryPoint, VertexBinary, ShaderFormat,
            CombinedSamplers)
        || !LowerSpirvToOpenGL(
            Device.GetGraphicsAPI(), EShaderStage::Fragment,
            EffectiveDesc.FragmentShader.EntryPoint, FragmentBinary, FragmentShaderFormat,
            CombinedSamplers))
        return false;

    if (VertexBinary.IsEmpty()
        || FragmentBinary.IsEmpty()
        || static_cast<uint64_t>(VertexBinary.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())
        || static_cast<uint64_t>(FragmentBinary.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
    {
        return false;
    }

    FRHIShaderModuleDesc VertexModule;
    VertexModule.Stage = ERHIShaderStage::Vertex;
    VertexModule.Format = ShaderFormat;
    VertexModule.Code = VertexBinary.GetData();
    VertexModule.CodeSize = static_cast<uint64_t>(VertexBinary.Num());
    VertexModule.EntryPoint = Device.GetGraphicsAPI() == ERenderGraphicsAPI::OpenGL
        ? "main" : EffectiveDesc.VertexShader.EntryPoint.CStr();
    VertexModule.DebugName = EffectiveDesc.DebugName.IsEmpty() ? nullptr : EffectiveDesc.DebugName.CStr();

    FRHIShaderModuleDesc FragmentModule;
    FragmentModule.Stage = ERHIShaderStage::Fragment;
    FragmentModule.Format = FragmentShaderFormat;
    FragmentModule.Code = FragmentBinary.GetData();
    FragmentModule.CodeSize = static_cast<uint64_t>(FragmentBinary.Num());
    FragmentModule.EntryPoint = Device.GetGraphicsAPI() == ERenderGraphicsAPI::OpenGL
        ? "main" : EffectiveDesc.FragmentShader.EntryPoint.CStr();
    FragmentModule.DebugName = EffectiveDesc.DebugName.IsEmpty() ? nullptr : EffectiveDesc.DebugName.CStr();

    FShaderProgram CreatedProgram;
    if (!CreatedProgram.Create(
            Device, VertexModule, FragmentModule, ProgramParameters,
            VertexInputs, CombinedSamplers))
    {
        return false;
    }

    TArray<FString> SourceDependencies = VertexReflection.Dependencies;
    for (const FString& Dependency : FragmentReflection.Dependencies)
    {
        bool bAlreadyAdded = false;
        for (const FString& Existing : SourceDependencies)
        {
            if (Existing == Dependency)
            {
                bAlreadyAdded = true;
                break;
            }
        }
        if (!bAlreadyAdded)
            SourceDependencies.Add(Dependency);
    }
    CreatedProgram.SetSourceDependencies(SourceDependencies);

    OutProgram = eastl::move(CreatedProgram);
    return true;
}

bool FShaderProgramBuilder::CompileAndCreate(
    FRenderDevice& Device,
    const FShaderComputeProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    FShaderProgramCompileDesc ProgramDesc;
    ProgramDesc.ComputeShader = Desc.ComputeShader;
    ProgramDesc.DebugName = Desc.DebugName;
    return CompileAndCreate(Device, ProgramDesc, OutProgram);
}
