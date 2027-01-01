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
        if (SemanticEquals(Semantic, "POSITION") && SemanticIndex == 0)
        {
            OutElement = ERenderVertexElement::Position;
            return true;
        }
        if (SemanticEquals(Semantic, "NORMAL") && SemanticIndex == 0)
        {
            OutElement = ERenderVertexElement::Normal;
            return true;
        }
        if (SemanticEquals(Semantic, "TANGENT") && SemanticIndex == 0)
        {
            OutElement = ERenderVertexElement::Tangent;
            return true;
        }
        if ((SemanticEquals(Semantic, "BINORMAL") || SemanticEquals(Semantic, "BITANGENT"))
            && SemanticIndex == 0)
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
        if (SemanticEquals(Semantic, "BLENDINDICES") && SemanticIndex == 0)
        {
            OutElement = ERenderVertexElement::BlendIndices;
            return true;
        }
        if ((SemanticEquals(Semantic, "BLENDWEIGHT") || SemanticEquals(Semantic, "BLENDWEIGHTS"))
            && SemanticIndex == 0)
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

    bool SemanticsEqual(const FString& Left, const FString& Right)
    {
        const int32_t Length = Left.Len();
        if (Length != Right.Len())
            return false;

        const char* A = Left.CStr();
        const char* B = Right.CStr();
        for (int32_t Index = 0; Index < Length; ++Index)
        {
            char UpperA = A[Index];
            char UpperB = B[Index];
            if (UpperA >= 'a' && UpperA <= 'z')
                UpperA = static_cast<char>(UpperA - 'a' + 'A');
            if (UpperB >= 'a' && UpperB <= 'z')
                UpperB = static_cast<char>(UpperB - 'a' + 'A');
            if (UpperA != UpperB)
                return false;
        }
        return true;
    }

    bool IsSemantic(const FShaderInterfaceVariable& Variable, const char* Semantic)
    {
        return SemanticEquals(Variable.Semantic, Semantic);
    }

    bool AreInterfaceTypesCompatible(
        const FShaderInterfaceVariable& Producer,
        const FShaderInterfaceVariable& Consumer)
    {
        if (Producer.ScalarType == EShaderScalarType::Unknown
            || Consumer.ScalarType == EShaderScalarType::Unknown
            || Producer.ComponentCount == 0 || Consumer.ComponentCount == 0)
        {
            return false;
        }
        return Producer.ScalarType == Consumer.ScalarType
            && Producer.ComponentCount == Consumer.ComponentCount
            && Producer.RowCount == Consumer.RowCount
            && Producer.ColumnCount == Consumer.ColumnCount
            && Producer.ArrayCount == Consumer.ArrayCount;
    }

    bool IsDirect3DAPI(ERenderGraphicsAPI GraphicsAPI)
    {
        return GraphicsAPI == ERenderGraphicsAPI::Direct3D11
            || GraphicsAPI == ERenderGraphicsAPI::Direct3D12;
    }

    bool ValidateVertexPositionOutput(
        const FShaderStageInterface& Vertex,
        const FString& DebugName)
    {
        const FShaderInterfaceVariable* Position = nullptr;
        for (const FShaderInterfaceVariable& Output : Vertex.Outputs)
        {
            if (!IsSemantic(Output, "SV_POSITION"))
                continue;
            if (Position)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_DUPLICATE_SYSTEM_VALUE: '{}': vertex shader declares SV_Position more than once.",
                    DebugName.CStr());
                return false;
            }
            Position = &Output;
        }

        if (!Position)
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_MISSING_VERTEX_POSITION: '{}': vertex shader must write SV_Position.",
                DebugName.CStr());
            return false;
        }

        if (Position->ScalarType != EShaderScalarType::Float
            || Position->ComponentCount != 4
            || Position->RowCount != 1
            || Position->ColumnCount != 1
            || Position->ArrayCount != 1)
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_INVALID_VERTEX_POSITION: '{}': SV_Position must be a single float4 value (reflected scalar={}, components={}, rows={}, columns={}, arrayCount={}).",
                DebugName.CStr(), static_cast<uint32_t>(Position->ScalarType),
                static_cast<uint32_t>(Position->ComponentCount),
                static_cast<uint32_t>(Position->RowCount),
                static_cast<uint32_t>(Position->ColumnCount),
                static_cast<uint32_t>(Position->ArrayCount));
            return false;
        }
        return true;
    }

    bool ValidateFragmentOutputs(
        const FShaderStageInterface& Fragment,
        const FString& DebugName)
    {
        TArray<uint32_t> ColorTargetIndices;
        bool bValid = true;
        for (const FShaderInterfaceVariable& Output : Fragment.Outputs)
        {
            const bool bColorTarget = IsSemantic(Output, "SV_TARGET");
            const bool bDepthOutput = IsSemantic(Output, "SV_DEPTH")
                || IsSemantic(Output, "SV_DEPTHGREATEREQUAL")
                || IsSemantic(Output, "SV_DEPTHLESSEQUAL");
            const bool bCoverageOutput = IsSemantic(Output, "SV_COVERAGE");

            if (!bColorTarget && !bDepthOutput && !bCoverageOutput)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_UNSUPPORTED_FRAGMENT_OUTPUT: '{}': pixel output '{}' is not supported. Use SV_Target[n], SV_Depth, or SV_Coverage.",
                    DebugName.CStr(), Output.Semantic.CStr());
                bValid = false;
                continue;
            }

            if (bColorTarget)
            {
                for (uint32_t ExistingIndex : ColorTargetIndices)
                {
                    if (ExistingIndex == Output.SemanticIndex)
                    {
                        TELOS_LOG(LogCore, Error,
                            "[Shaders] E_SHADER_DUPLICATE_FRAGMENT_TARGET: '{}': SV_Target{} is declared more than once.",
                            DebugName.CStr(), Output.SemanticIndex);
                        bValid = false;
                        break;
                    }
                }
                ColorTargetIndices.Add(Output.SemanticIndex);
                if (Output.ComponentCount == 0 || Output.ComponentCount > 4
                    || Output.RowCount != 1 || Output.ColumnCount != 1
                    || Output.ArrayCount != 1
                    || (Output.ScalarType != EShaderScalarType::Float
                        && Output.ScalarType != EShaderScalarType::Int
                        && Output.ScalarType != EShaderScalarType::UInt))
                {
                    TELOS_LOG(LogCore, Error,
                        "[Shaders] E_SHADER_INVALID_FRAGMENT_TARGET_TYPE: '{}': SV_Target{} must be a 1-4 component float, int, or uint value.",
                        DebugName.CStr(), Output.SemanticIndex);
                    bValid = false;
                }
            }
            else if ((bDepthOutput || bCoverageOutput)
                && (Output.ComponentCount != 1
                    || Output.RowCount != 1 || Output.ColumnCount != 1
                    || Output.ArrayCount != 1
                    || (bDepthOutput && Output.ScalarType != EShaderScalarType::Float)
                    || (bCoverageOutput && Output.ScalarType != EShaderScalarType::UInt)))
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_INVALID_FRAGMENT_SYSTEM_OUTPUT: '{}': {}{} has an unsupported type.",
                    DebugName.CStr(), Output.Semantic.CStr(), Output.SemanticIndex);
                bValid = false;
            }
        }
        return bValid;
    }

    bool ValidateDirect3DStageSignature(
        const FShaderStageInterface& Vertex,
        const FShaderStageInterface& Fragment,
        const FString& DebugName)
    {
        // D3D stage linkage compares the pixel input signature against the
        // ordered prefix of the vertex output signature. System values supplied
        // by rasterization (front-face, sample index, coverage, etc.) are not
        // vertex-to-pixel varyings; SV_Position is and must remain in order.
        TArray<const FShaderInterfaceVariable*> VertexSignature;
        TArray<const FShaderInterfaceVariable*> FragmentSignature;
        for (const FShaderInterfaceVariable& Output : Vertex.Outputs)
        {
            if (!Output.bSystemValue || IsSemantic(Output, "SV_POSITION"))
                VertexSignature.Add(&Output);
        }
        for (const FShaderInterfaceVariable& Input : Fragment.Inputs)
        {
            if (!Input.bSystemValue || IsSemantic(Input, "SV_POSITION"))
                FragmentSignature.Add(&Input);
        }

        if (FragmentSignature.Num() > VertexSignature.Num())
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_STAGE_SIGNATURE_MISMATCH: '{}': pixel shader consumes {} inter-stage parameters, but the vertex shader only produces {}.",
                DebugName.CStr(), FragmentSignature.Num(), VertexSignature.Num());
            return false;
        }

        bool bValid = true;
        for (int32_t Index = 0; Index < FragmentSignature.Num(); ++Index)
        {
            const FShaderInterfaceVariable& Produced = *VertexSignature[Index];
            const FShaderInterfaceVariable& Consumed = *FragmentSignature[Index];
            if (!SemanticsEqual(Produced.Semantic, Consumed.Semantic)
                || Produced.SemanticIndex != Consumed.SemanticIndex)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_D3D_SIGNATURE_ORDER_MISMATCH: '{}': pixel input {}{} at signature position {} does not match vertex output {}{} at that position. D3D shader inputs must match the ordered prefix of the preceding stage output. Reorder the pixel input fields or move unused vertex outputs after the consumed fields.",
                    DebugName.CStr(), Consumed.Semantic.CStr(),
                    Consumed.SemanticIndex, Index,
                    Produced.Semantic.CStr(), Produced.SemanticIndex);
                bValid = false;
                continue;
            }

            if (!AreInterfaceTypesCompatible(Produced, Consumed))
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_STAGE_INTERFACE_TYPE_MISMATCH: '{}': {}{} differs between vertex output and pixel input (scalar={}, components={}, rows={}, columns={}, arrayCount={} versus scalar={}, components={}, rows={}, columns={}, arrayCount={}).",
                    DebugName.CStr(), Consumed.Semantic.CStr(),
                    Consumed.SemanticIndex,
                    static_cast<uint32_t>(Produced.ScalarType),
                    static_cast<uint32_t>(Produced.ComponentCount),
                    static_cast<uint32_t>(Produced.RowCount),
                    static_cast<uint32_t>(Produced.ColumnCount),
                    static_cast<uint32_t>(Produced.ArrayCount),
                    static_cast<uint32_t>(Consumed.ScalarType),
                    static_cast<uint32_t>(Consumed.ComponentCount),
                    static_cast<uint32_t>(Consumed.RowCount),
                    static_cast<uint32_t>(Consumed.ColumnCount),
                    static_cast<uint32_t>(Consumed.ArrayCount));
                bValid = false;
            }
        }
        return bValid;
    }

    bool ValidateNonDirect3DStageInterfaces(
        ERenderGraphicsAPI GraphicsAPI,
        const FShaderStageInterface& Vertex,
        const FShaderStageInterface& Fragment,
        const FString& DebugName)
    {
        bool bCompatible = true;
        const bool bLocationBasedLinkage =
            GraphicsAPI == ERenderGraphicsAPI::Vulkan
            || GraphicsAPI == ERenderGraphicsAPI::OpenGL
            || GraphicsAPI == ERenderGraphicsAPI::OpenGLES;

        for (const FShaderInterfaceVariable& Input : Fragment.Inputs)
        {
            if (Input.bSystemValue)
                continue;

            const FShaderInterfaceVariable* Match = nullptr;
            for (const FShaderInterfaceVariable& Output : Vertex.Outputs)
            {
                if (!Output.bSystemValue
                    && SemanticsEqual(Output.Semantic, Input.Semantic)
                    && Output.SemanticIndex == Input.SemanticIndex)
                {
                    Match = &Output;
                    break;
                }
            }

            if (!Match)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_UNWRITTEN_FRAGMENT_INPUT: '{}': pixel input {}{} is not written by the vertex shader.",
                    DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex);
                bCompatible = false;
                continue;
            }

            if (bLocationBasedLinkage && Match->Location != Input.Location)
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_STAGE_LOCATION_MISMATCH: '{}': {}{} has vertex output location {} but pixel input location {}. The selected backend links these stages by location.",
                    DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex,
                    Match->Location, Input.Location);
                bCompatible = false;
            }

            if (!AreInterfaceTypesCompatible(*Match, Input))
            {
                TELOS_LOG(LogCore, Error,
                    "[Shaders] E_SHADER_STAGE_INTERFACE_TYPE_MISMATCH: '{}': {}{} has incompatible reflected types between vertex and pixel stages.",
                    DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex);
                bCompatible = false;
            }
        }
        return bCompatible;
    }

    bool ValidateUniqueSemantics(
        const TArray<FShaderInterfaceVariable>& Variables,
        const char* StageDirection,
        const FString& DebugName)
    {
        bool bValid = true;
        for (int32_t Index = 0; Index < Variables.Num(); ++Index)
        {
            const FShaderInterfaceVariable& Variable = Variables[Index];
            for (int32_t PreviousIndex = 0; PreviousIndex < Index; ++PreviousIndex)
            {
                const FShaderInterfaceVariable& Previous = Variables[PreviousIndex];
                if (SemanticsEqual(Previous.Semantic, Variable.Semantic)
                    && Previous.SemanticIndex == Variable.SemanticIndex)
                {
                    TELOS_LOG(LogCore, Error,
                        "[Shaders] E_SHADER_DUPLICATE_STAGE_SEMANTIC: '{}': {} declares semantic {}{} more than once.",
                        DebugName.CStr(), StageDirection,
                        Variable.Semantic.CStr(), Variable.SemanticIndex);
                    bValid = false;
                    break;
                }
            }
        }
        return bValid;
    }

    bool AreStageInterfacesCompatible(
        ERenderGraphicsAPI GraphicsAPI,
        const FShaderStageInterface& Vertex,
        const FShaderStageInterface& Fragment,
        const FString& DebugName)
    {
        bool bCompatible = ValidateVertexPositionOutput(Vertex, DebugName);
        bCompatible = ValidateFragmentOutputs(Fragment, DebugName) && bCompatible;
        bCompatible = ValidateUniqueSemantics(
            Vertex.Inputs, "vertex input", DebugName) && bCompatible;
        bCompatible = ValidateUniqueSemantics(
            Vertex.Outputs, "vertex output", DebugName) && bCompatible;
        bCompatible = ValidateUniqueSemantics(
            Fragment.Inputs, "pixel input", DebugName) && bCompatible;

        const bool bStagesCompatible = IsDirect3DAPI(GraphicsAPI)
            ? ValidateDirect3DStageSignature(Vertex, Fragment, DebugName)
            : ValidateNonDirect3DStageInterfaces(GraphicsAPI, Vertex, Fragment, DebugName);
        return bStagesCompatible && bCompatible;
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
        bool bEnabled = true;

        ~FShaderOutputCleanup()
        {
            if (!bEnabled)
                return;
            if (!Vertex.bKeepIntermediate && !Vertex.OutputPath.IsEmpty())
                FFileSystem::RemoveFile(Vertex.OutputPath);
            if (!Fragment.bKeepIntermediate && !Fragment.OutputPath.IsEmpty())
                FFileSystem::RemoveFile(Fragment.OutputPath);
        }
    };

    struct FComputeShaderOutputCleanup
    {
        const FShaderCompileDesc& Compute;
        bool bEnabled = true;

        ~FComputeShaderOutputCleanup()
        {
            if (bEnabled && !Compute.bKeepIntermediate && !Compute.OutputPath.IsEmpty())
                FFileSystem::RemoveFile(Compute.OutputPath);
        }
    };

    bool ApplyCompilerTarget(
        ERenderGraphicsAPI GraphicsAPI,
        FShaderCompileDesc& CompileDesc,
        ERHIShaderBinaryFormat& OutFormat)
    {
        EShaderCompilerBackend Backend;
        switch (GraphicsAPI)
        {
        case ERenderGraphicsAPI::Vulkan: Backend = EShaderCompilerBackend::Vulkan; break;
        case ERenderGraphicsAPI::Direct3D11: Backend = EShaderCompilerBackend::Direct3D11; break;
        case ERenderGraphicsAPI::Direct3D12: Backend = EShaderCompilerBackend::Direct3D12; break;
        case ERenderGraphicsAPI::Metal: Backend = EShaderCompilerBackend::Metal; break;
        case ERenderGraphicsAPI::OpenGL: Backend = EShaderCompilerBackend::OpenGL; break;
        case ERenderGraphicsAPI::OpenGLES: Backend = EShaderCompilerBackend::OpenGLES; break;
        case ERenderGraphicsAPI::Default:
        default:
            TELOS_LOG(LogCore, Error,
                "[Shaders] Cannot select a shader target without a concrete graphics API.");
            return false;
        }

        if (!FShaderCompiler::ConfigureCompileTarget(Backend, CompileDesc))
            return false;

        // Backend target selection is shared with ShaderCooker. The RHI builder
        // only translates the compiler's output kind into its own binary enum.
        if (CompileDesc.Target == "spirv")
            OutFormat = ERHIShaderBinaryFormat::SPIRV;
        else if (CompileDesc.Target == "dxbc")
            OutFormat = ERHIShaderBinaryFormat::DXBC;
        else if (CompileDesc.Target == "dxil")
            OutFormat = ERHIShaderBinaryFormat::DXIL;
        else if (CompileDesc.Target == "metal")
            OutFormat = ERHIShaderBinaryFormat::MSL;
        else
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] Compiler target '{}' has no matching RHI shader format.",
                CompileDesc.Target.CStr());
            return false;
        }
        return true;
    }

    bool HasInMemoryCookedArtifacts(const FShaderCompileDesc& Desc)
    {
        return !Desc.BinaryBytes.IsEmpty() || !Desc.ReflectionBytes.IsEmpty();
    }

    bool HasUsableCookedStage(const FShaderCompileDesc& Desc)
    {
        if (HasInMemoryCookedArtifacts(Desc))
            return !Desc.BinaryBytes.IsEmpty() && !Desc.ReflectionBytes.IsEmpty();
        return !Desc.OutputPath.IsEmpty();
    }

    bool LoadCookedStage(
        const FShaderCompileDesc& Desc,
        EShaderStage Stage,
        FShaderStageInterface* OutInterface,
        FShaderStageReflection* OutReflection)
    {
        if (HasInMemoryCookedArtifacts(Desc))
        {
            return FShaderCompiler::LoadCompiledStage(
                Desc.BinaryBytes,
                Desc.ReflectionBytes,
                Desc.DependencyFilePath,
                Stage,
                Desc.EntryPoint,
                Desc.BindingShifts,
                OutInterface,
                OutReflection);
        }

        const FString ReflectionPath = Desc.ReflectionPath.IsEmpty()
            ? FString((std::string(Desc.OutputPath.CStr())
                + ".reflection.json").c_str())
            : Desc.ReflectionPath;
        return FShaderCompiler::LoadCompiledStage(
            Desc.OutputPath,
            ReflectionPath,
            Desc.DependencyFilePath,
            Stage,
            Desc.EntryPoint,
            Desc.BindingShifts,
            OutInterface,
            OutReflection);
    }

    bool ReadCompiledShader(const FShaderCompileDesc& Desc, TArray<uint8_t>& OutBinary)
    {
        OutBinary.Empty();
        if (!Desc.BinaryBytes.IsEmpty())
        {
            OutBinary = Desc.BinaryBytes;
            return !OutBinary.IsEmpty();
        }
        if (Desc.OutputPath.IsEmpty())
            return false;

        if (!FFileSystem::ReadFile(
                Desc.OutputPath, OutBinary,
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
        FShaderProgram& OutProgram,
        bool bUseCooked)
    {
        if (Desc.ComputeShader.Stage != EShaderStage::Compute
            || (!bUseCooked
                ? (Desc.ComputeShader.OutputPath.IsEmpty()
                    || !Desc.ComputeShader.IsValid())
                : !HasUsableCookedStage(Desc.ComputeShader)))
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
        FComputeShaderOutputCleanup Cleanup{ EffectiveDesc.ComputeShader, !bUseCooked };

        FShaderStageReflection Reflection;
        const bool bStageLoaded = bUseCooked
            ? LoadCookedStage(
                EffectiveDesc.ComputeShader,
                EShaderStage::Compute,
                nullptr, &Reflection)
            : FShaderCompiler::CompileComputeToTarget(
                EffectiveDesc.ComputeShader, &Reflection);
        if (!bStageLoaded)
            return false;

        TArray<FShaderProgramParameter> ProgramParameters;
        if (!MergeStageParameters(Reflection, ERHIShaderStage::Compute, ProgramParameters))
            return false;
        if (!ValidateProgramCapabilities(Device, ProgramParameters, true))
            return false;

        TArray<uint8_t> ComputeBinary;
        if (!ReadCompiledShader(EffectiveDesc.ComputeShader, ComputeBinary))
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

static bool CreateProgramInternal(
    FRenderDevice& Device,
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram,
    bool bUseCooked)
{
    if (Desc.IsCompute())
        return CompileComputeProgram(Device, Desc, OutProgram, bUseCooked);

    if ((!bUseCooked
            ? (Desc.VertexShader.OutputPath.IsEmpty()
                || Desc.FragmentShader.OutputPath.IsEmpty()
                || !Desc.VertexShader.IsValid()
                || !Desc.FragmentShader.IsValid())
            : (!HasUsableCookedStage(Desc.VertexShader)
                || !HasUsableCookedStage(Desc.FragmentShader)))
        || Desc.VertexShader.Stage != EShaderStage::Vertex
        || Desc.FragmentShader.Stage != EShaderStage::Fragment
        || (!HasInMemoryCookedArtifacts(Desc.VertexShader)
            && !HasInMemoryCookedArtifacts(Desc.FragmentShader)
            && Desc.VertexShader.OutputPath == Desc.FragmentShader.OutputPath))
    {
        TELOS_LOG(LogCore, Error,
            "[Shaders] E_SHADER_PROGRAM_DESCRIPTION_INVALID: '{}': graphics programs require valid vertex and pixel stages with distinct output paths.",
            Desc.DebugName.CStr());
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
        TELOS_LOG(LogCore, Error,
            "[Shaders] E_SHADER_TARGET_MISMATCH: '{}': vertex and pixel stages could not be compiled to the same target format.",
            Desc.DebugName.CStr());
        return false;
    }

    FShaderStageInterface VertexInterface;
    FShaderStageInterface FragmentInterface;
    FShaderStageReflection VertexReflection;
    FShaderStageReflection FragmentReflection;
    FShaderOutputCleanup Cleanup{
        EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader, !bUseCooked};
    const bool bStagesReady = bUseCooked
        ? LoadCookedStage(
            EffectiveDesc.VertexShader,
            EShaderStage::Vertex,
            &VertexInterface, &VertexReflection)
            && LoadCookedStage(
                EffectiveDesc.FragmentShader,
                EShaderStage::Fragment,
                &FragmentInterface, &FragmentReflection)
        : FShaderCompiler::CompileProgramToTarget(
            EffectiveDesc.VertexShader, EffectiveDesc.FragmentShader,
            &VertexInterface, &FragmentInterface,
            &VertexReflection, &FragmentReflection);
    if (!bStagesReady)
        return false;

    TArray<FShaderProgramParameter> ProgramParameters;
    if (!MergeStageParameters(VertexReflection, ERHIShaderStage::Vertex, ProgramParameters)
        || !MergeStageParameters(FragmentReflection, ERHIShaderStage::Fragment, ProgramParameters))
    {
        return false;
    }
    if (!ValidateProgramCapabilities(Device, ProgramParameters, false))
        return false;

    if (!AreStageInterfacesCompatible(
            Device.GetGraphicsAPI(), VertexInterface, FragmentInterface, Desc.DebugName))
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
        {
            TELOS_LOG(LogCore, Error,
                "[Shaders] E_SHADER_UNSUPPORTED_VERTEX_INPUT: '{}': vertex input '{}'{} is not exposed by TelosEngine's vertex layout. Supported attributes are POSITION0, NORMAL0, TANGENT0, BINORMAL0, TEXCOORD0-1, COLOR0, BLENDINDICES0, and BLENDWEIGHT0.",
                Desc.DebugName.CStr(), Input.Semantic.CStr(), Input.SemanticIndex);
            return false;
        }
        FShaderVertexInput Entry;
        Entry.Element = Element;
        Entry.Location = Input.Location;
        VertexInputs.Add(Entry);
    }

    TArray<uint8_t> VertexBinary;
    TArray<uint8_t> FragmentBinary;
    if (!ReadCompiledShader(EffectiveDesc.VertexShader, VertexBinary)
        || !ReadCompiledShader(EffectiveDesc.FragmentShader, FragmentBinary))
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
        TELOS_LOG(LogCore, Error,
            "[Shaders] E_SHADER_RHI_MODULE_CREATION_FAILED: '{}': the RHI rejected validated shader modules or their reflected resource layout.",
            Desc.DebugName.CStr());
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
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    return CreateProgramInternal(Device, Desc, OutProgram, false);
}

bool FShaderProgramBuilder::CreateFromCooked(
    FRenderDevice& Device,
    const FShaderProgramCompileDesc& Desc,
    FShaderProgram& OutProgram)
{
    return CreateProgramInternal(Device, Desc, OutProgram, true);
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
