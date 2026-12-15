#include "Rendering/ShaderProgramBuilder.h"

#include <limits>
#include <filesystem>
#include <system_error>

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

    ERHIShaderScalarType ToRHIScalarType(EShaderScalarType Type)
    {
        switch (Type)
        {
        case EShaderScalarType::Bool: return ERHIShaderScalarType::Bool;
        case EShaderScalarType::Int: return ERHIShaderScalarType::Int;
        case EShaderScalarType::UInt: return ERHIShaderScalarType::UInt;
        case EShaderScalarType::Float: return ERHIShaderScalarType::Float;
        case EShaderScalarType::Double: return ERHIShaderScalarType::Double;
        default: return ERHIShaderScalarType::Unknown;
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

    void CopyInterface(
        const FShaderStageInterface& Source,
        FRHIShaderStageInterface& Destination)
    {
        for (const FShaderInterfaceVariable& Variable : Source.Inputs)
        {
            FRHIShaderVarying& Varying = Destination.Inputs.Emplace();
            Varying.Name = Variable.Name;
            Varying.Semantic = Variable.Semantic;
            Varying.SemanticIndex = Variable.SemanticIndex;
            Varying.Location = Variable.Location;
            Varying.ScalarType = ToRHIScalarType(Variable.ScalarType);
            Varying.ComponentCount = Variable.ComponentCount;
            Varying.bSystemValue = Variable.bSystemValue;
        }
        for (const FShaderInterfaceVariable& Variable : Source.Outputs)
        {
            FRHIShaderVarying& Varying = Destination.Outputs.Emplace();
            Varying.Name = Variable.Name;
            Varying.Semantic = Variable.Semantic;
            Varying.SemanticIndex = Variable.SemanticIndex;
            Varying.Location = Variable.Location;
            Varying.ScalarType = ToRHIScalarType(Variable.ScalarType);
            Varying.ComponentCount = Variable.ComponentCount;
            Varying.bSystemValue = Variable.bSystemValue;
        }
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
            Candidate.BindingSlot = Source.BindingSlot == 0
                ? Source.BindingIndex : Source.BindingSlot;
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
                TELOS_LOG(LogCore, Error,
                    "[Shaders] Shader parameter '{}' has incompatible declarations across stages.",
                    Candidate.Name.CStr());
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
}

bool FShaderProgramBuilder::CompileAndCreate(
    IRHIDevice& Device,
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    if (!Desc.VertexShader.IsValid()
        || !Desc.FragmentShader.IsValid()
        || Desc.VertexShader.Stage != EShaderStage::Vertex
        || Desc.FragmentShader.Stage != EShaderStage::Fragment
        || Desc.VertexShader.OutputPath == Desc.FragmentShader.OutputPath)
    {
        return false;
    }

    const FRHIShaderCompilerOptions CompilerOptions = Device.GetShaderCompilerOptions();
    if (!CompilerOptions.IsValid())
    {
        return false;
    }

    const char* SlangTarget = nullptr;
    switch (CompilerOptions.SourceLanguage)
    {
    case ERHIShaderSourceLanguage::GLSL: SlangTarget = "glsl"; break;
    case ERHIShaderSourceLanguage::SPIRV: SlangTarget = "spirv"; break;
    case ERHIShaderSourceLanguage::HLSL: SlangTarget = "hlsl"; break;
    case ERHIShaderSourceLanguage::MSL: SlangTarget = "metal"; break;
    case ERHIShaderSourceLanguage::WGSL: SlangTarget = "wgsl"; break;
    default: return false;
    }

    FShaderProgramCompileDesc EffectiveDesc = Desc;
    EffectiveDesc.VertexShader.IntermediateTarget = SlangTarget;
    EffectiveDesc.FragmentShader.IntermediateTarget = SlangTarget;
    EffectiveDesc.VertexShader.IntermediateProfile = CompilerOptions.Profile;
    EffectiveDesc.FragmentShader.IntermediateProfile = CompilerOptions.Profile;
    const bool bColumnMajorMatrices =
        CompilerOptions.MatrixLayout == ERHIShaderMatrixLayout::ColumnMajor;
    EffectiveDesc.VertexShader.bColumnMajorMatrices = bColumnMajorMatrices;
    EffectiveDesc.FragmentShader.bColumnMajorMatrices = bColumnMajorMatrices;

    FShaderStageInterface VertexInterface;
    FShaderStageInterface FragmentInterface;
    FShaderStageReflection VertexReflection;
    FShaderStageReflection FragmentReflection;
    FIntermediateShaderCleanup Cleanup{EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader};
    if (!FShaderCompiler::CompileProgramToIntermediate(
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

    FRHIShaderCompileDesc VertexCompileDesc;
    VertexCompileDesc.SourcePath = EffectiveDesc.VertexShader.OutputPath;
    VertexCompileDesc.WorkingDirectory = EffectiveDesc.VertexShader.WorkingDirectory;
    VertexCompileDesc.EntryPoint = EffectiveDesc.VertexShader.EntryPoint;
    VertexCompileDesc.Stage = ToRHIStage(EffectiveDesc.VertexShader.Stage);
    VertexCompileDesc.SourceLanguage = CompilerOptions.SourceLanguage;
    CopyInterface(VertexInterface, VertexCompileDesc.Interface);

    FRHIShaderCompileDesc FragmentCompileDesc;
    FragmentCompileDesc.SourcePath = EffectiveDesc.FragmentShader.OutputPath;
    FragmentCompileDesc.WorkingDirectory = EffectiveDesc.FragmentShader.WorkingDirectory;
    FragmentCompileDesc.EntryPoint = EffectiveDesc.FragmentShader.EntryPoint;
    FragmentCompileDesc.Stage = ToRHIStage(EffectiveDesc.FragmentShader.Stage);
    FragmentCompileDesc.SourceLanguage = CompilerOptions.SourceLanguage;
    CopyInterface(FragmentInterface, FragmentCompileDesc.Interface);

    TArray<uint8_t> VertexBinary;
    TArray<uint8_t> FragmentBinary;
    if (!Device.CompileShader(VertexCompileDesc, VertexBinary)
        || !Device.CompileShader(FragmentCompileDesc, FragmentBinary))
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
    RHIDesc.VertexShaderData = VertexBinary.GetData();
    RHIDesc.VertexShaderSize = static_cast<uint32_t>(VertexBinary.Num());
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
