#include "Materials/MaterialInterface.h"
#include "Materials/MaterialSerialization.h"

#include "Async/ThreadContext.h"

#include <cstring>
#include <limits>

namespace
{
    bool IsValidStencilFace(const FRenderStencilFaceState& Face)
    {
        return static_cast<uint8_t>(Face.Compare)
                <= static_cast<uint8_t>(ERenderDepthCompare::Never)
            && static_cast<uint8_t>(Face.StencilFail)
                <= static_cast<uint8_t>(ERenderStencilOperation::DecrementWrap)
            && static_cast<uint8_t>(Face.DepthFail)
                <= static_cast<uint8_t>(ERenderStencilOperation::DecrementWrap)
            && static_cast<uint8_t>(Face.Pass)
                <= static_cast<uint8_t>(ERenderStencilOperation::DecrementWrap);
    }

    bool IsValidRenderPipelineState(const FRenderPipelineState& State)
    {
        if (static_cast<uint8_t>(State.CullMode)
                > static_cast<uint8_t>(ERenderCullMode::CounterClockwise)
            || static_cast<uint8_t>(State.DepthCompare)
                > static_cast<uint8_t>(ERenderDepthCompare::Never)
            || static_cast<uint8_t>(State.FrontFace)
                > static_cast<uint8_t>(ERenderFrontFace::CounterClockwise)
            || static_cast<uint8_t>(State.PolygonMode)
                > static_cast<uint8_t>(ERenderPolygonMode::Point)
            || State.SampleCount == 0
            || !IsValidStencilFace(State.FrontStencil)
            || !IsValidStencilFace(State.BackStencil)
            || State.ColorBlendStates.Num() > 16)
            return false;

        for (const FRenderBlendAttachmentState& Blend : State.ColorBlendStates)
        {
            if (static_cast<uint8_t>(Blend.SourceColor)
                    > static_cast<uint8_t>(ERenderBlendFactor::OneMinusConstantAlpha)
                || static_cast<uint8_t>(Blend.DestinationColor)
                    > static_cast<uint8_t>(ERenderBlendFactor::OneMinusConstantAlpha)
                || static_cast<uint8_t>(Blend.ColorOperation)
                    > static_cast<uint8_t>(ERenderBlendOperation::Maximum)
                || static_cast<uint8_t>(Blend.SourceAlpha)
                    > static_cast<uint8_t>(ERenderBlendFactor::OneMinusConstantAlpha)
                || static_cast<uint8_t>(Blend.DestinationAlpha)
                    > static_cast<uint8_t>(ERenderBlendFactor::OneMinusConstantAlpha)
                || static_cast<uint8_t>(Blend.AlphaOperation)
                    > static_cast<uint8_t>(ERenderBlendOperation::Maximum)
                || (static_cast<uint8_t>(Blend.WriteMask) & ~0x0Fu) != 0)
                return false;
        }
        return true;
    }
}

bool SerializeMaterialPipelineState(FArchive& Ar, FRenderPipelineState& State)
{
    if (Ar.IsSaving() && !IsValidRenderPipelineState(State))
    {
        Ar.SetError();
        return false;
    }

    Ar << State.CullMode;
    Ar << State.DepthCompare;
    Ar << State.bDepthTest;
    Ar << State.bDepthWrite;
    Ar << State.bBlendEnabled;
    Ar << State.FrontFace;
    Ar << State.PolygonMode;
    Ar << State.bDepthClampEnabled;
    Ar << State.bDepthBiasEnabled;
    Ar << State.DepthBiasConstant;
    Ar << State.DepthBiasSlope;
    Ar << State.DepthBiasClamp;
    Ar << State.bStencilTest;
    Ar << State.StencilReadMask;
    Ar << State.StencilWriteMask;
    Ar << State.FrontStencil.Compare;
    Ar << State.FrontStencil.StencilFail;
    Ar << State.FrontStencil.DepthFail;
    Ar << State.FrontStencil.Pass;
    Ar << State.BackStencil.Compare;
    Ar << State.BackStencil.StencilFail;
    Ar << State.BackStencil.DepthFail;
    Ar << State.BackStencil.Pass;
    Ar << State.bAlphaToCoverage;
    Ar << State.SampleCount;

    uint32_t BlendCount = Ar.IsSaving()
        ? static_cast<uint32_t>(State.ColorBlendStates.Num()) : 0;
    Ar << BlendCount;
    if (Ar.IsError())
        return false;

    if (Ar.IsLoading())
    {
        if (BlendCount > 16 || BlendCount > Ar.GetMaxContainerElements())
        {
            Ar.SetError();
            return false;
        }
        State.ColorBlendStates.Empty();
        State.ColorBlendStates.Reserve(static_cast<int32_t>(BlendCount));
    }
    else if (BlendCount != static_cast<uint32_t>(State.ColorBlendStates.Num()))
    {
        Ar.SetError();
        return false;
    }

    for (uint32_t Index = 0; Index < BlendCount && !Ar.IsError(); ++Index)
    {
        FRenderBlendAttachmentState* Blend = Ar.IsSaving()
            ? &State.ColorBlendStates[static_cast<int32_t>(Index)]
            : &State.ColorBlendStates.Emplace();
        Ar << Blend->bEnabled;
        Ar << Blend->SourceColor;
        Ar << Blend->DestinationColor;
        Ar << Blend->ColorOperation;
        Ar << Blend->SourceAlpha;
        Ar << Blend->DestinationAlpha;
        Ar << Blend->AlphaOperation;
        Ar << Blend->WriteMask;
    }

    if (Ar.IsLoading() && !Ar.IsError() && !IsValidRenderPipelineState(State))
        Ar.SetError();
    return !Ar.IsError();
}

namespace
{
    constexpr uint32_t MaxMaterialParameterBytes = 4u * 1024u * 1024u;
    constexpr uint16_t MaxMaterialParameterCount = 1024;

    bool IsKnownParameterType(EMaterialParameterType Type)
    {
        return static_cast<uint8_t>(Type)
            <= static_cast<uint8_t>(EMaterialParameterType::Texture2D);
    }

    uint32_t GetParameterElementSize(EMaterialParameterType Type)
    {
        switch (Type)
        {
        case EMaterialParameterType::Float:
        case EMaterialParameterType::Int:
        case EMaterialParameterType::UInt:
            return 4;
        case EMaterialParameterType::Float2:
        case EMaterialParameterType::Int2:
        case EMaterialParameterType::UInt2:
            return 8;
        case EMaterialParameterType::Float3:
        case EMaterialParameterType::Int3:
        case EMaterialParameterType::UInt3:
            return 12;
        case EMaterialParameterType::Float4:
        case EMaterialParameterType::Int4:
        case EMaterialParameterType::UInt4:
            return 16;
        case EMaterialParameterType::Texture2D:
        default:
            return 0;
        }
    }

    bool IsValidParameterPayload(const FMaterialParameter& Parameter)
    {
        if (Parameter.Name.IsEmpty() || Parameter.Count == 0
            || Parameter.Count > MaxMaterialParameterCount
            || !IsKnownParameterType(Parameter.Type))
            return false;

        if (Parameter.Type == EMaterialParameterType::Texture2D)
            return Parameter.Count == 1
                && Parameter.Data.IsEmpty()
                && !Parameter.Texture.IsNull();

        const uint64_t ExpectedSize =
            static_cast<uint64_t>(GetParameterElementSize(Parameter.Type))
            * Parameter.Count;
        return ExpectedSize > 0
            && ExpectedSize == static_cast<uint64_t>(Parameter.Data.Num())
            && ExpectedSize <= MaxMaterialParameterBytes
            && Parameter.Texture.IsNull();
    }
}

bool FMaterialParameter::Serialize(FArchive& Ar)
{
    if (Ar.IsSaving() && !IsValidParameterPayload(*this))
    {
        Ar.SetError();
        return false;
    }

    Ar << Name;
    Ar << Type;
    Ar << Count;

    uint32_t DataSize = Ar.IsSaving()
        ? static_cast<uint32_t>(Data.Num()) : 0;
    Ar << DataSize;
    if (Ar.IsError())
        return false;

    if (Ar.IsLoading())
    {
        if (DataSize > MaxMaterialParameterBytes)
        {
            Ar.SetError();
            return false;
        }
        Data.Empty();
        if (DataSize > 0)
            Data.SetNum(static_cast<int32_t>(DataSize));
    }
    else if (DataSize != static_cast<uint32_t>(Data.Num())
        || DataSize > MaxMaterialParameterBytes)
    {
        Ar.SetError();
        return false;
    }

    if (DataSize > 0)
        Ar.SerializeBytes(Data.GetData(), DataSize);
    Ar << Texture;

    if (Ar.IsLoading() && !Ar.IsError() && !IsValidParameterPayload(*this))
        Ar.SetError();
    return !Ar.IsError();
}

const FMaterialParameter* RMaterialInterface::FindParameter(const FString& Name) const
{
    for (const FMaterialParameter& Parameter : Parameters)
        if (Parameter.Name == Name)
            return &Parameter;
    return nullptr;
}

bool RMaterialInterface::SetParameterData(
    const FString& Name,
    EMaterialParameterType Type,
    const void* Data,
    uint32_t Size,
    uint16_t Count)
{
    FThreadContext::CheckGameThread("RMaterialInterface::SetParameterData");
    if (Type == EMaterialParameterType::Texture2D || !Data)
        return false;

    FMaterialParameter Candidate;
    Candidate.Name = Name;
    Candidate.Type = Type;
    Candidate.Count = Count;
    if (Size > MaxMaterialParameterBytes || Size > static_cast<uint32_t>(TArray<uint8_t>::MaxSize))
        return false;
    Candidate.Data.SetNum(static_cast<int32_t>(Size));
    if (Size > 0)
        std::memcpy(Candidate.Data.GetData(), Data, Size);
    if (!IsValidParameterPayload(Candidate))
        return false;

    for (FMaterialParameter& Existing : Parameters)
    {
        if (Existing.Name == Name)
        {
            Existing = eastl::move(Candidate);
            return true;
        }
    }

    Parameters.Add(eastl::move(Candidate));
    return true;
}

bool RMaterialInterface::SetFloatParameter(const FString& Name, float Value)
{
    return SetParameterData(Name, EMaterialParameterType::Float,
        &Value, sizeof(Value), 1);
}

bool RMaterialInterface::SetIntParameter(const FString& Name, int32_t Value)
{
    return SetParameterData(Name, EMaterialParameterType::Int,
        &Value, sizeof(Value), 1);
}

bool RMaterialInterface::SetUIntParameter(const FString& Name, uint32_t Value)
{
    return SetParameterData(Name, EMaterialParameterType::UInt,
        &Value, sizeof(Value), 1);
}

bool RMaterialInterface::SetVectorParameter(
    const FString& Name,
    const float* Values,
    uint8_t ComponentCount)
{
    if (!Values || ComponentCount < 2 || ComponentCount > 4)
        return false;
    const EMaterialParameterType Type = ComponentCount == 2
        ? EMaterialParameterType::Float2
        : ComponentCount == 3
            ? EMaterialParameterType::Float3
            : EMaterialParameterType::Float4;
    return SetParameterData(Name, Type, Values,
        static_cast<uint32_t>(sizeof(float) * ComponentCount), 1);
}

bool RMaterialInterface::SetIntVectorParameter(
    const FString& Name, const int32_t* Values, uint8_t ComponentCount)
{
    if (!Values || ComponentCount < 2 || ComponentCount > 4)
        return false;
    const EMaterialParameterType Type = ComponentCount == 2
        ? EMaterialParameterType::Int2
        : ComponentCount == 3
            ? EMaterialParameterType::Int3
            : EMaterialParameterType::Int4;
    return SetParameterData(Name, Type, Values,
        static_cast<uint32_t>(sizeof(int32_t) * ComponentCount), 1);
}

bool RMaterialInterface::SetUIntVectorParameter(
    const FString& Name, const uint32_t* Values, uint8_t ComponentCount)
{
    if (!Values || ComponentCount < 2 || ComponentCount > 4)
        return false;
    const EMaterialParameterType Type = ComponentCount == 2
        ? EMaterialParameterType::UInt2
        : ComponentCount == 3
            ? EMaterialParameterType::UInt3
            : EMaterialParameterType::UInt4;
    return SetParameterData(Name, Type, Values,
        static_cast<uint32_t>(sizeof(uint32_t) * ComponentCount), 1);
}

bool RMaterialInterface::SetColorParameter(const FString& Name, const float RGBA[4])
{
    return SetVectorParameter(Name, RGBA, 4);
}

bool RMaterialInterface::SetTextureParameter(
    const FString& Name,
    const FString& TextureAssetPath)
{
    FThreadContext::CheckGameThread("RMaterialInterface::SetTextureParameter");
    if (Name.IsEmpty() || TextureAssetPath.IsEmpty())
        return false;

    FMaterialParameter Candidate;
    Candidate.Name = Name;
    Candidate.Type = EMaterialParameterType::Texture2D;
    Candidate.Count = 1;
    Candidate.Texture.SetPath(TextureAssetPath);
    for (FMaterialParameter& Existing : Parameters)
    {
        if (Existing.Name == Name)
        {
            Existing = eastl::move(Candidate);
            return true;
        }
    }
    Parameters.Add(eastl::move(Candidate));
    return true;
}

bool RMaterialInterface::RemoveParameter(const FString& Name)
{
    FThreadContext::CheckGameThread("RMaterialInterface::RemoveParameter");
    for (int32_t Index = 0; Index < Parameters.Num(); ++Index)
    {
        if (Parameters[Index].Name == Name)
        {
            Parameters.RemoveAt(Index);
            return true;
        }
    }
    return false;
}

void RMaterialInterface::ClearParameters()
{
    FThreadContext::CheckGameThread("RMaterialInterface::ClearParameters");
    Parameters.Empty();
}

void RMaterialInterface::GatherAssetDependencies(TArray<FString>& OutPaths) const
{
    for (const FMaterialParameter& Parameter : Parameters)
    {
        if (Parameter.Type == EMaterialParameterType::Texture2D
            && !Parameter.Texture.IsNull())
        {
            OutPaths.Add(Parameter.Texture.GetPath());
        }
    }
}

void RMaterialInterface::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    // Asset envelope v2 predates authored material parameters. Preserve its
    // original derived-field layout when loading older material files.
    if (Ar.GetFormatVersion() == 2)
        return;

    uint32_t Count = Ar.IsSaving()
        ? static_cast<uint32_t>(Parameters.Num()) : 0;
    Ar << Count;
    if (Ar.IsError())
        return;

    if (Ar.IsLoading())
    {
        if (Count > Ar.GetMaxContainerElements())
        {
            Ar.SetError();
            return;
        }
        Parameters.Empty();
        Parameters.Reserve(static_cast<int32_t>(Count));
    }
    else if (Count != static_cast<uint32_t>(Parameters.Num()))
    {
        Ar.SetError();
        return;
    }

    for (uint32_t Index = 0; Index < Count && !Ar.IsError(); ++Index)
    {
        if (Ar.IsLoading())
        {
            FMaterialParameter& Parameter = Parameters.Emplace();
            Ar << Parameter;
            if (Ar.IsError())
                return;
            for (uint32_t Previous = 0; Previous < Index; ++Previous)
            {
                if (Parameters[static_cast<int32_t>(Previous)].Name == Parameter.Name)
                {
                    Ar.SetError();
                    return;
                }
            }
        }
        else
        {
            FMaterialParameter& Parameter = Parameters[static_cast<int32_t>(Index)];
            Ar << Parameter;
        }
    }
}
