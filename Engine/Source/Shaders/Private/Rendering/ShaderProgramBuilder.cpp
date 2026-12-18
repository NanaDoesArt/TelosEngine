#include "Rendering/ShaderProgramBuilder.h"

#include <limits>
#include <filesystem>
#include <system_error>\n#include <fstream>

namespace
{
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
        const FShaderStageInterface& Fragment)
    {
        for (const FShaderInterfaceVariable& FragmentInput : Fragment.Inputs)
        {
            if (FragmentInput.bSystemValue) continue;
            bool bMatched = false;
            for (const FShaderInterfaceVariable& VertexOutput : Vertex.Outputs)
            {
                if (!VertexOutput.bSystemValue
                    && VertexOutput.Semantic == FragmentInput.Semantic
                    && VertexOutput.SemanticIndex == FragmentInput.SemanticIndex)
                {
                    if (VertexOutput.Location != FragmentInput.Location
                        || VertexOutput.ScalarType != FragmentInput.ScalarType
                        || VertexOutput.ComponentCount != FragmentInput.ComponentCount)
                    {
                        return false;
                    }
                    bMatched = true;
                    break;
                }
            }
            if (!bMatched) return false;
        }
        return true;
    }

    ERHIShaderParameterKind ToRHIParameterKind(EShaderParameterKind Kind)
    {
        switch (Kind)
        {
        case EShaderParameterKind::Uniform: return ERHIShaderParameterKind::Uniform;
        case EShaderParameterKind::UniformBuffer: return ERHIShaderParameterKind::UniformBuffer;
        case EShaderParameterKind::Texture: return ERHIShaderParameterKind::Texture;
        case EShaderParameterKind::Sampler: return ERHIShaderParameterKind::Sampler;
        case EShaderParameterKind::StorageTexture: return ERHIShaderParameterKind::StorageTexture;
        case EShaderParameterKind::StorageBuffer: return ERHIShaderParameterKind::StorageBuffer;
        default: return ERHIShaderParameterKind::Uniform;
        }
    }

    ERHIShaderParameterValueType ToRHIParameterValueType(EShaderParameterValueType Type)
    {
        switch (Type)
        {
        case EShaderParameterValueType::Scalar: return ERHIShaderParameterValueType::Scalar;
        case EShaderParameterValueType::Vector: return ERHIShaderParameterValueType::Vector;
        case EShaderParameterValueType::Matrix: return ERHIShaderParameterValueType::Matrix;
        case EShaderParameterValueType::Texture: return ERHIShaderParameterValueType::Texture;
        case EShaderParameterValueType::Sampler: return ERHIShaderParameterValueType::Sampler;
        case EShaderParameterValueType::Storage: return ERHIShaderParameterValueType::Storage;
        default: return ERHIShaderParameterValueType::Unknown;
        }
    }

    ERHIShaderParameterAccess ToRHIParameterAccess(EShaderParameterAccess Access)
    {
        switch (Access)
        {
        case EShaderParameterAccess::ReadOnly: return ERHIShaderParameterAccess::ReadOnly;
        case EShaderParameterAccess::WriteOnly: return ERHIShaderParameterAccess::WriteOnly;
        case EShaderParameterAccess::ReadWrite: return ERHIShaderParameterAccess::ReadWrite;
        default: return ERHIShaderParameterAccess::None;
        }
    }

    bool AreParametersCompatible(
        const FRHIShaderParameter& A,
        const FRHIShaderParameter& B)
    {
        return A.Name == B.Name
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
            && A.BindingIndex == B.BindingIndex
            && A.BindingSlot == B.BindingSlot
            && A.Access == B.Access;
    }

    bool MergeStageParameters(
        const FShaderStageReflection& StageReflection,
        ERHIShaderStage Stage,
        TArray<FRHIShaderParameter>& InOutParameters)
    {
        const uint8_t StageMask = RHIShaderStageBit(Stage);
        for (const FShaderStageParameter& Source : StageReflection.Parameters)
        {
            if (Source.Name.IsEmpty())
                continue;

            FRHIShaderParameter Candidate;
            Candidate.Name = Source.Name;
            Candidate.TypeName = Source.TypeName;
            Candidate.Kind = ToRHIParameterKind(Source.Kind);
            Candidate.ValueType = ToRHIParameterValueType(Source.ValueType);
            Candidate.ScalarType = ToRHIScalarType(Source.ScalarType);
            Candidate.ComponentCount = Source.ComponentCount;
            Candidate.RowCount = Source.RowCount;
            Candidate.ColumnCount = Source.ColumnCount;
            Candidate.ArrayCount = Source.ArrayCount;
            Candidate.Offset = Source.Offset;
            Candidate.Size = Source.Size;
            Candidate.BindingIndex = Source.BindingIndex;
            Candidate.BindingSlot = Source.BindingSlot;
            Candidate.Access = ToRHIParameterAccess(Source.Access);
            Candidate.StageMask = StageMask;
            Candidate.bUsed = Source.bUsed;

            FRHIShaderParameter* Existing = nullptr;
            for (FRHIShaderParameter& Parameter : InOutParameters)
            {
                if (Parameter.Name == Candidate.Name)
                {
                    Existing = &Parameter;
                    break;
                }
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

    struct FIntermediateShaderCleanup
    {
        const FShaderCompileDesc& Vertex;
        const FShaderCompileDesc& Fragment;

        ~FIntermediateShaderCleanup()
        {
            std::error_code Error;
            if (!Vertex.bKeepIntermediate && !Vertex.OutputPath.IsEmpty())
            {
                std::filesystem::remove(Vertex.OutputPath.CStr(), Error);
            }
            Error.clear();
            if (!Fragment.bKeepIntermediate && !Fragment.OutputPath.IsEmpty())
            {
                std::filesystem::remove(Fragment.OutputPath.CStr(), Error);
            }
        }
    };

    struct FIntermediateComputeCleanup
    {
        const FShaderCompileDesc& Compute;

        ~FIntermediateComputeCleanup()
        {
            if (!Compute.bKeepIntermediate && !Compute.OutputPath.IsEmpty())
            {
                std::error_code Error;
                std::filesystem::remove(Compute.OutputPath.CStr(), Error);
            }
        }
    };

    struct FShaderTargetInfo
    {
        const char* Target = nullptr;
        const char* Profile = nullptr;
        ERHIShaderBinaryFormat Format = ERHIShaderBinaryFormat::Unknown;
    };

    bool ResolveShaderTarget(ERHIGraphicsAPI GraphicsAPI, FShaderTargetInfo& OutTarget)
    {
        switch (GraphicsAPI)
        {
        case ERHIGraphicsAPI::Vulkan:
            OutTarget = { "spirv", "glsl_450", ERHIShaderBinaryFormat::SPIRV };
            return true;
        case ERHIGraphicsAPI::D3D11:
            OutTarget = { "dxbc", "sm_5_0", ERHIShaderBinaryFormat::DXBC };
            return true;
        case ERHIGraphicsAPI::D3D12:
            OutTarget = { "dxil", "sm_6_0", ERHIShaderBinaryFormat::DXIL };
            return true;
        case ERHIGraphicsAPI::Metal:
            // Slang's Metal target selects the platform language version itself.
            OutTarget = { "metal", "", ERHIShaderBinaryFormat::MSL };
            return true;
        case ERHIGraphicsAPI::OpenGL:
            // Slang emits Vulkan-flavoured GLSL. This path is intended for the
            // modern desktop GL binding model; it is not an ESSL fallback.
            OutTarget = { "glsl", "glsl_450", ERHIShaderBinaryFormat::GLSL };
            return true;
        case ERHIGraphicsAPI::OpenGLES:
            TELOS_LOG(LogCore, Error,
                "[Shaders] Slang does not emit GLSL ES. OpenGLES needs an ESSL translation path.");
            return false;
        case ERHIGraphicsAPI::Default:
        default:
            TELOS_LOG(LogCore, Error,
                "[Shaders] Cannot select a shader target without a concrete graphics API.");
            return false;
        }
    }

    bool ApplyCompilerTarget(
        ERHIGraphicsAPI GraphicsAPI,
        FShaderCompileDesc& CompileDesc,
        ERHIShaderBinaryFormat& OutFormat)
    {
        FShaderTargetInfo Target;
        if (!ResolveShaderTarget(GraphicsAPI, Target))
            return false;

        CompileDesc.Target = Target.Target;
        CompileDesc.Profile = Target.Profile;
        // The engine's matrix convention is normalized by Slang for all targets.
        CompileDesc.bColumnMajorMatrices = true;
        OutFormat = Target.Format;
        return true;
    }

    bool ReadCompiledShader(const FString& OutputPath, TArray<uint8_t>& OutBinary)
    {
        if (OutputPath.IsEmpty())
            return false;

        std::ifstream Input(OutputPath.CStr(), std::ios::binary | std::ios::ate);
        if (!Input)
            return false;

        const std::streamoff FileSize = Input.tellg();
        if (FileSize <= 0
            || static_cast<uint64_t>(FileSize)
                > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
        {
            return false;
        }

        OutBinary.resize(static_cast<size_t>(FileSize));
        Input.seekg(0, std::ios::beg);
        Input.read(reinterpret_cast<char*>(OutBinary.GetData()), static_cast<std::streamsize>(FileSize));
        if (Input.gcount() != static_cast<std::streamsize>(FileSize))
        {
            OutBinary.clear();
            return false;
        }
        return true;
    }

    bool CompileComputeProgram(
        IRHIDevice& Device,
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
        FIntermediateComputeCleanup Cleanup{ EffectiveDesc.ComputeShader };

        FShaderStageReflection Reflection;
        if (!FShaderCompiler::CompileComputeToTarget(EffectiveDesc.ComputeShader, &Reflection))
            return false;

        TArray<FRHIShaderParameter> ProgramParameters;
        if (!MergeStageParameters(Reflection, ERHIShaderStage::Compute, ProgramParameters))
            return false;

        TArray<uint8_t> ComputeBinary;
        if (!ReadCompiledShader(EffectiveDesc.ComputeShader.OutputPath, ComputeBinary))
            return false;

        FRHIComputeShaderProgramDesc RHIDesc;
        RHIDesc.ComputeShaderFormat = ShaderFormat;
        RHIDesc.ComputeShaderFormat = ShaderFormat;
    RHIDesc.ComputeShaderData = ComputeBinary.GetData();
        RHIDesc.ComputeShaderSize = static_cast<uint32_t>(ComputeBinary.Num());
        for (uint32_t Index = 0; Index < 3; ++Index)
        {
            RHIDesc.ThreadGroupSize[Index] = Reflection.ThreadGroupSize[Index]
                ? Reflection.ThreadGroupSize[Index]
                : 1;
        }
        RHIDesc.DebugName = EffectiveDesc.DebugName.IsEmpty()
            ? nullptr : EffectiveDesc.DebugName.CStr();

        FShaderProgram CreatedProgram;
        if (!CreatedProgram.Create(Device, RHIDesc, ProgramParameters))
            return false;

        OutProgram = eastl::move(CreatedProgram);
        return true;
    }
}

bool FShaderProgramBuilder::CompileAndCreate(
    IRHIDevice& Device,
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
    FIntermediateShaderCleanup Cleanup{EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader};
    if (!FShaderCompiler::CompileProgramToTarget(
        EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader,
        &VertexInterface, &FragmentInterface,
        &VertexReflection, &FragmentReflection))
    {
        return false;
    }

    TArray<FRHIShaderParameter> ProgramParameters;
    if (!MergeStageParameters(VertexReflection, ERHIShaderStage::Vertex, ProgramParameters)
        || !MergeStageParameters(FragmentReflection, ERHIShaderStage::Fragment, ProgramParameters))
    {
        return false;
    }

    if (!AreStageInterfacesCompatible(VertexInterface, FragmentInterface))
    {
        return false;
    }

    TArray<uint8_t> VertexBinary;
    TArray<uint8_t> FragmentBinary;
    if (!ReadCompiledShader(EffectiveDesc.VertexShader.OutputPath, VertexBinary)
        || !ReadCompiledShader(EffectiveDesc.FragmentShader.OutputPath, FragmentBinary))
    {
        return false;
    }

    if (VertexBinary.IsEmpty()
        || FragmentBinary.IsEmpty()
        || static_cast<uint64_t>(VertexBinary.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())
        || static_cast<uint64_t>(FragmentBinary.Num())
            > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
    {
        return false;
    }

    FRHIShaderProgramDesc RHIDesc;
    RHIDesc.VertexShaderFormat = ShaderFormat;
    RHIDesc.VertexShaderData = VertexBinary.GetData();
    RHIDesc.VertexShaderSize = static_cast<uint32_t>(VertexBinary.Num());
    RHIDesc.FragmentShaderFormat = FragmentShaderFormat;
    RHIDesc.FragmentShaderData = FragmentBinary.GetData();
    RHIDesc.FragmentShaderSize = static_cast<uint32_t>(FragmentBinary.Num());
    RHIDesc.DebugName = EffectiveDesc.DebugName.IsEmpty() ? nullptr : EffectiveDesc.DebugName.CStr();

    FShaderProgram CreatedProgram;
    if (!CreatedProgram.Create(Device, RHIDesc, ProgramParameters))
    {
        return false;
    }

    OutProgram = eastl::move(CreatedProgram);
    return true;
}

bool FShaderProgramBuilder::CompileAndCreate(
    IRHIDevice& Device,
    const FShaderComputeProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    FShaderProgramCompileDesc ProgramDesc;
    ProgramDesc.ComputeShader = Desc.ComputeShader;
    ProgramDesc.DebugName = Desc.DebugName;
    return CompileAndCreate(Device, ProgramDesc, OutProgram);
}
