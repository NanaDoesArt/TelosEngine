#include "RenderCore/Material.h"

#include "RenderCore/RenderTargetResource.h"

#include <cstring>

#include "Logging/Log.h"

namespace
{
    uint64_t MakeMaterialShaderSourceHash(const FShaderProgramSourceDesc& Source)
    {
        uint64_t Hash = 1469598103934665603ull;
        const auto MixByte = [&Hash](uint8_t Value)
        {
            Hash ^= Value;
            Hash *= 1099511628211ull;
        };
        const auto MixInteger = [&MixByte](uint64_t Value)
        {
            for (uint32_t Shift = 0; Shift < 64; Shift += 8)
                MixByte(static_cast<uint8_t>(Value >> Shift));
        };
        const auto MixString = [&MixByte](const FString& Value)
        {
            const char* Text = Value.CStr();
            if (Text)
            {
                while (*Text)
                    MixByte(static_cast<uint8_t>(*Text++));
            }
            // Delimit adjacent strings so different field boundaries cannot alias.
            MixByte(0xff);
        };
        const auto MixStringArray = [&MixInteger, &MixString](const TArray<FString>& Values)
        {
            MixInteger(static_cast<uint64_t>(Values.Num()));
            for (const FString& Value : Values)
                MixString(Value);
        };

        MixString(Source.VertexSourcePath);
        MixString(Source.FragmentSourcePath);
        MixString(Source.ComputeSourcePath);
        MixString(Source.VertexSource);
        MixString(Source.FragmentSource);
        MixString(Source.ComputeSource);
        MixString(Source.VertexEntryPoint);
        MixString(Source.FragmentEntryPoint);
        MixString(Source.ComputeEntryPoint);
        MixString(Source.ShaderSourceIdentity);
        MixString(Source.WorkingDirectory);
        MixStringArray(Source.IncludeDirectories);
        MixStringArray(Source.Definitions);
        MixString(Source.DebugName);
        MixByte(Source.bKeepIntermediate ? 1 : 0);
        return Hash == 0 ? 1 : Hash;
    }

    constexpr uint64_t MaterialBatchHashOffset = 1469598103934665603ull;
    constexpr uint64_t MaterialBatchHashPrime = 1099511628211ull;

    void MixMaterialHashByte(uint64_t& Hash, uint8_t Value)
    {
        Hash ^= Value;
        Hash *= MaterialBatchHashPrime;
    }

    void MixMaterialHashInteger(uint64_t& Hash, uint64_t Value)
    {
        for (uint32_t Shift = 0; Shift < 64; Shift += 8)
            MixMaterialHashByte(Hash, static_cast<uint8_t>(Value >> Shift));
    }

    void MixMaterialHashString(uint64_t& Hash, const FString& Value)
    {
        const char* Text = Value.CStr();
        uint64_t Length = 0;
        if (Text)
            while (Text[Length] != '\0')
                ++Length;
        MixMaterialHashInteger(Hash, Length);
        for (uint64_t Index = 0; Index < Length; ++Index)
            MixMaterialHashByte(Hash, static_cast<uint8_t>(Text[Index]));
    }

    void MixMaterialHashBytes(uint64_t& Hash, const TArray<uint8_t>& Bytes)
    {
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(Bytes.Num()));
        for (uint8_t Byte : Bytes)
            MixMaterialHashByte(Hash, Byte);
    }

    void MixMaterialHashFloat(uint64_t& Hash, float Value)
    {
        // FRenderPipelineState equality treats +0 and -0 as equal.
        uint32_t Bits = 0;
        if (Value != 0.0f)
            std::memcpy(&Bits, &Value, sizeof(Bits));
        MixMaterialHashInteger(Hash, Bits);
    }

    void MixMaterialHashStencilFace(uint64_t& Hash, const FRenderStencilFaceState& Face)
    {
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(Face.Compare));
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(Face.StencilFail));
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(Face.DepthFail));
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(Face.Pass));
    }

    void MixMaterialHashPipelineState(uint64_t& Hash, const FRenderPipelineState& State)
    {
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(State.CullMode));
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(State.DepthCompare));
        MixMaterialHashInteger(Hash, State.bDepthTest);
        MixMaterialHashInteger(Hash, State.bDepthWrite);
        MixMaterialHashInteger(Hash, State.bBlendEnabled);
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(State.FrontFace));
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(State.PolygonMode));
        MixMaterialHashInteger(Hash, State.bDepthClampEnabled);
        MixMaterialHashInteger(Hash, State.bDepthBiasEnabled);
        MixMaterialHashFloat(Hash, State.DepthBiasConstant);
        MixMaterialHashFloat(Hash, State.DepthBiasSlope);
        MixMaterialHashFloat(Hash, State.DepthBiasClamp);
        MixMaterialHashInteger(Hash, State.bStencilTest);
        MixMaterialHashInteger(Hash, State.StencilReadMask);
        MixMaterialHashInteger(Hash, State.StencilWriteMask);
        MixMaterialHashStencilFace(Hash, State.FrontStencil);
        MixMaterialHashStencilFace(Hash, State.BackStencil);
        MixMaterialHashInteger(Hash, State.bAlphaToCoverage);
        MixMaterialHashInteger(Hash, State.SampleCount);
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(State.ColorBlendStates.Num()));
        for (const FRenderBlendAttachmentState& Blend : State.ColorBlendStates)
        {
            MixMaterialHashInteger(Hash, Blend.bEnabled);
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.SourceColor));
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.DestinationColor));
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.ColorOperation));
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.SourceAlpha));
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.DestinationAlpha));
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.AlphaOperation));
            MixMaterialHashInteger(Hash, static_cast<uint64_t>(Blend.WriteMask));
        }
    }

    bool AreMaterialShaderSourcesEqual(
        const FShaderProgramSourceDesc& A,
        const FShaderProgramSourceDesc& B)
    {
        if (A.VertexSourcePath != B.VertexSourcePath
            || A.FragmentSourcePath != B.FragmentSourcePath
            || A.ComputeSourcePath != B.ComputeSourcePath
            || A.VertexSource != B.VertexSource
            || A.FragmentSource != B.FragmentSource
            || A.ComputeSource != B.ComputeSource
            || A.VertexEntryPoint != B.VertexEntryPoint
            || A.FragmentEntryPoint != B.FragmentEntryPoint
            || A.ComputeEntryPoint != B.ComputeEntryPoint
            || A.ShaderSourceIdentity != B.ShaderSourceIdentity
            || A.WorkingDirectory != B.WorkingDirectory
            || A.DebugName != B.DebugName
            || A.bKeepIntermediate != B.bKeepIntermediate
            || A.IncludeDirectories.Num() != B.IncludeDirectories.Num()
            || A.Definitions.Num() != B.Definitions.Num())
        {
            return false;
        }
        for (int32_t Index = 0; Index < A.IncludeDirectories.Num(); ++Index)
            if (A.IncludeDirectories[Index] != B.IncludeDirectories[Index])
                return false;
        for (int32_t Index = 0; Index < A.Definitions.Num(); ++Index)
            if (A.Definitions[Index] != B.Definitions[Index])
                return false;
        return true;
    }

    bool IsMaterialUniformTypeCompatible(
        EMaterialParameterType Type,
        const FShaderProgramParameter& Parameter)
    {
        if (Parameter.Kind != ERenderShaderParameterKind::Uniform
            || Parameter.RowCount != 1 || Parameter.ColumnCount != 1)
            return false;

        ERenderShaderScalarType Scalar = ERenderShaderScalarType::Unknown;
        uint8_t Components = 0;
        switch (Type)
        {
        case EMaterialParameterType::Float: Scalar = ERenderShaderScalarType::Float; Components = 1; break;
        case EMaterialParameterType::Float2: Scalar = ERenderShaderScalarType::Float; Components = 2; break;
        case EMaterialParameterType::Float3: Scalar = ERenderShaderScalarType::Float; Components = 3; break;
        case EMaterialParameterType::Float4: Scalar = ERenderShaderScalarType::Float; Components = 4; break;
        case EMaterialParameterType::Int: Scalar = ERenderShaderScalarType::Int; Components = 1; break;
        case EMaterialParameterType::Int2: Scalar = ERenderShaderScalarType::Int; Components = 2; break;
        case EMaterialParameterType::Int3: Scalar = ERenderShaderScalarType::Int; Components = 3; break;
        case EMaterialParameterType::Int4: Scalar = ERenderShaderScalarType::Int; Components = 4; break;
        case EMaterialParameterType::UInt: Scalar = ERenderShaderScalarType::UInt; Components = 1; break;
        case EMaterialParameterType::UInt2: Scalar = ERenderShaderScalarType::UInt; Components = 2; break;
        case EMaterialParameterType::UInt3: Scalar = ERenderShaderScalarType::UInt; Components = 3; break;
        case EMaterialParameterType::UInt4: Scalar = ERenderShaderScalarType::UInt; Components = 4; break;
        case EMaterialParameterType::Texture2D: return false;
        }
        return Parameter.ScalarType == Scalar
            && Parameter.ComponentCount == Components;
    }

    uint32_t GetMaterialUniformElementSize(EMaterialParameterType Type)
    {
        switch (Type)
        {
        case EMaterialParameterType::Float:
        case EMaterialParameterType::Int:
        case EMaterialParameterType::UInt: return 4;
        case EMaterialParameterType::Float2:
        case EMaterialParameterType::Int2:
        case EMaterialParameterType::UInt2: return 8;
        case EMaterialParameterType::Float3:
        case EMaterialParameterType::Int3:
        case EMaterialParameterType::UInt3: return 12;
        case EMaterialParameterType::Float4:
        case EMaterialParameterType::Int4:
        case EMaterialParameterType::UInt4: return 16;
        case EMaterialParameterType::Texture2D:
        default: return 0;
        }
    }

    bool BuildMaterialUniformUpload(
        const FMaterialNamedUniformValue& Value,
        uint32_t ExpectedSize,
        TArray<uint8_t>& OutData)
    {
        const uint32_t ElementSize = GetMaterialUniformElementSize(Value.Type);
        if (ElementSize == 0 || Value.Count == 0
            || static_cast<uint64_t>(ElementSize) * Value.Count
                != static_cast<uint64_t>(Value.Data.Num())
            || ExpectedSize % Value.Count != 0)
            return false;

        const uint32_t ElementStride = ExpectedSize / Value.Count;
        if (ElementStride < ElementSize)
            return false;

        OutData.SetNum(static_cast<int32_t>(ExpectedSize));
        std::memset(OutData.GetData(), 0, ExpectedSize);
        for (uint16_t Index = 0; Index < Value.Count; ++Index)
        {
            std::memcpy(
                OutData.GetData() + static_cast<uint32_t>(Index) * ElementStride,
                Value.Data.GetData() + static_cast<uint32_t>(Index) * ElementSize,
                ElementSize);
        }
        return true;
    }

    bool ApplyNamedUniformValues(
        FDrawPacket& Packet,
        const TArray<FMaterialNamedUniformValue>& Values,
        const TArray<FMaterialResolvedUniformBinding>& Resolved)
    {
        if (Values.Num() != Resolved.Num())
            return false;

        for (int32_t Index = 0; Index < Values.Num(); ++Index)
        {
            const FMaterialNamedUniformValue& Value = Values[Index];
            const FMaterialResolvedUniformBinding& Binding = Resolved[Index];
            if (!Binding.Parameter || !Binding.Uniform.IsValid()
                || Binding.UploadSize == 0)
            {
                return false;
            }

            if (Binding.UploadSize == static_cast<uint32_t>(Value.Data.Num()))
            {
                Packet.SetUniformData(
                    Binding.Uniform, Value.Data.GetData(),
                    Binding.UploadSize, Value.Count);
                continue;
            }

            TArray<uint8_t> UploadData;
            if (!BuildMaterialUniformUpload(Value, Binding.UploadSize, UploadData))
                return false;
            Packet.SetUniformData(
                Binding.Uniform, UploadData.GetData(),
                Binding.UploadSize, Value.Count);
        }
        return true;
    }

    bool ApplyNamedTextureValues(
        FDrawPacket& Packet,
        const TArray<FMaterialNamedTextureValue>& Values,
        const TArray<FMaterialResolvedTextureBinding>& Resolved)
    {
        if (Values.Num() != Resolved.Num())
            return false;

        for (int32_t Index = 0; Index < Values.Num(); ++Index)
        {
            const FMaterialNamedTextureValue& Value = Values[Index];
            const FMaterialResolvedTextureBinding& Binding = Resolved[Index];
            if (!Binding.Parameter || !Binding.Sampler.IsValid()
                || !Value.Texture.IsValid() || !Value.Texture->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Material texture '{}' does not match a valid shader resource binding.",
                    Value.Name.CStr());
                return false;
            }
            Packet.AddTextureBinding(0, Binding.Sampler, Value.Texture);
        }
        return true;
    }

    bool ApplyNamedUniformValues(
        FRenderPass& Pass,
        const TArray<FMaterialNamedUniformValue>& Values,
        const TArray<FMaterialResolvedUniformBinding>& Resolved)
    {
        if (Values.Num() != Resolved.Num())
            return false;

        for (int32_t Index = 0; Index < Values.Num(); ++Index)
        {
            const FMaterialNamedUniformValue& Value = Values[Index];
            const FMaterialResolvedUniformBinding& Binding = Resolved[Index];
            if (!Binding.Parameter || !Binding.Uniform.IsValid()
                || Binding.UploadSize == 0)
            {
                return false;
            }

            TArray<uint8_t> UploadData;
            if (!BuildMaterialUniformUpload(Value, Binding.UploadSize, UploadData)
                || !Pass.SetUniform(Binding.Uniform, UploadData.GetData(), Value.Count))
            {
                return false;
            }
        }
        return true;
    }

    bool ApplyNamedTextureValuesBorrowed(
        FDrawPacket& Packet,
        const TArray<FMaterialNamedTextureValue>& Values,
        const TArray<FMaterialResolvedTextureBinding>& Resolved)
    {
        if (Values.Num() != Resolved.Num())
            return false;

        for (int32_t Index = 0; Index < Values.Num(); ++Index)
        {
            const FMaterialNamedTextureValue& Value = Values[Index];
            const FMaterialResolvedTextureBinding& Binding = Resolved[Index];
            if (!Binding.Parameter || !Binding.Sampler.IsValid()
                || !Value.Texture.IsValid() || !Value.Texture->IsValid())
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Material texture '{}' does not match a valid shader resource binding.",
                    Value.Name.CStr());
                return false;
            }

            // The scene's FMaterial snapshot owns Value.Texture through the
            // corresponding graphics retirement fence.
            Packet.AddBorrowedTextureBinding(0, Binding.Sampler, *Value.Texture);
        }
        return true;
    }

    bool ApplyNamedTextureValues(
        FRenderPass& Pass,
        const TArray<FMaterialNamedTextureValue>& Values,
        const TArray<FMaterialResolvedTextureBinding>& Resolved)
    {
        if (Values.Num() != Resolved.Num())
            return false;

        for (int32_t Index = 0; Index < Values.Num(); ++Index)
        {
            const FMaterialNamedTextureValue& Value = Values[Index];
            const FMaterialResolvedTextureBinding& Binding = Resolved[Index];
            if (!Binding.Parameter || !Binding.Sampler.IsValid()
                || !Value.Texture.IsValid() || !Value.Texture->IsValid()
                || !Pass.BindTexture(0, Binding.Sampler, Value.Texture))
            {
                TELOS_LOG(LogCore, Warning,
                    "[RenderCore] Material texture '{}' does not match a valid shader resource binding.",
                    Value.Name.CStr());
                return false;
            }
        }
        return true;
    }
}

void FMaterial::SetShaderSource(const FShaderProgramSourceDesc& InSource)
{
    ShaderSource = InSource;
    ShaderSourceHash = MakeMaterialShaderSourceHash(ShaderSource);
    InvalidateNamedBindingCache();
}

void FMaterial::InvalidateNamedBindingCache()
{
    ++ParameterRevision;
    if (ParameterRevision == 0)
        ++ParameterRevision;
    CachedProgram = nullptr;
    CachedProgramOwner.Reset();
    CachedProgramParameterVersion = 0;
    CachedParameterRevision = 0;
    bResolvedNamedBindingsValid = false;
    ResolvedNamedUniforms.Empty();
    ResolvedNamedTextures.Empty();
}

bool FMaterial::ResolveNamedBindings(
    FShaderProgram& ResolvedProgram,
    const TSharedPtr<FShaderProgram>& ProgramOwner) const
{
    // Compare raw identities first. Copying ProgramOwner into a temporary
    // TSharedPtr on every cache hit would add and release two references per draw.
    const bool bProgramOwnerMatches = ProgramOwner.Get() == &ResolvedProgram;
    const bool bMaterialProgramMatches = Program.Get() == &ResolvedProgram;
    const uint64_t ProgramParameterVersion = ResolvedProgram.GetParameterVersion();
    if ((bProgramOwnerMatches || bMaterialProgramMatches)
        && CachedProgramOwner.Get() == &ResolvedProgram
        && CachedProgram == &ResolvedProgram
        && CachedProgramParameterVersion == ProgramParameterVersion
        && CachedParameterRevision == ParameterRevision)
    {
        return bResolvedNamedBindingsValid;
    }

    CachedProgram = &ResolvedProgram;
    if (bProgramOwnerMatches)
        CachedProgramOwner = ProgramOwner;
    else if (bMaterialProgramMatches)
        CachedProgramOwner = Program;
    else
        CachedProgramOwner.Reset();
    CachedProgramParameterVersion = ProgramParameterVersion;
    CachedParameterRevision = ParameterRevision;
    bResolvedNamedBindingsValid = true;
    ResolvedNamedUniforms.Empty();
    ResolvedNamedTextures.Empty();

    for (const FMaterialNamedUniformValue& Value : NamedUniformValues)
    {
        const FShaderProgramParameter* Parameter =
            ResolvedProgram.FindParameter(Value.Name.CStr());
        FShaderUniform* Uniform =
            ResolvedProgram.FindUniformBinding(Value.Name.CStr());
        uint32_t UploadSize = 0;
        if (!Parameter || !Uniform
            || !IsMaterialUniformTypeCompatible(Value.Type, *Parameter)
            || !ResolvedProgram.GetUniformUploadSize(
                Value.Name.CStr(), Value.Count, UploadSize))
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Material uniform '{}' does not match the resolved shader interface.",
                Value.Name.CStr());
            bResolvedNamedBindingsValid = false;
            ResolvedNamedUniforms.Empty();
            ResolvedNamedTextures.Empty();
            return false;
        }

        FMaterialResolvedUniformBinding& Binding = ResolvedNamedUniforms.Emplace();
        Binding.Uniform = *Uniform;
        Binding.Parameter = Parameter;
        Binding.UploadSize = UploadSize;
    }

    for (const FMaterialNamedTextureValue& Value : NamedTextureValues)
    {
        FShaderUniform* Sampler =
            ResolvedProgram.FindTextureBinding(Value.Name.CStr());
        const FShaderProgramParameter* Parameter =
            ResolvedProgram.FindParameter(Value.Name.CStr());
        if (!Sampler || !Parameter
            || Parameter->Kind != ERenderShaderParameterKind::Texture
            || Parameter->Dimension != ERenderShaderResourceDimension::Texture2D)
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderCore] Material texture '{}' does not match a valid shader resource binding.",
                Value.Name.CStr());
            bResolvedNamedBindingsValid = false;
            ResolvedNamedUniforms.Empty();
            ResolvedNamedTextures.Empty();
            return false;
        }

        FMaterialResolvedTextureBinding& Binding = ResolvedNamedTextures.Emplace();
        Binding.Sampler = *Sampler;
        Binding.Parameter = Parameter;
    }
    return true;
}

void FMaterial::SetUniformData(
    const FShaderUniform& Uniform,
    const void* Data,
    uint32_t Size,
    uint16_t Count)
{
    if (!Uniform.IsValid() || !Data || Size == 0 || Count == 0)
        return;

    for (FMaterialUniformValue& Value : UniformValues)
    {
        if (Value.Uniform.GetDesc().Name == Uniform.GetDesc().Name)
        {
            Value.Data.Empty();
            const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
            for (uint32_t Index = 0; Index < Size; ++Index)
                Value.Data.Add(Bytes[Index]);
            Value.Uniform = Uniform;
            Value.Count = Count;
            return;
        }
    }

    FMaterialUniformValue& Value = UniformValues.Emplace();
    Value.Uniform = Uniform;
    Value.Data.Empty();
    const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
    for (uint32_t Index = 0; Index < Size; ++Index)
        Value.Data.Add(Bytes[Index]);
    Value.Count = Count;
}

bool FMaterial::SetUniformData(
    const FString& Name,
    EMaterialParameterType Type,
    const void* Data,
    uint32_t Size,
    uint16_t Count)
{
    if (Name.IsEmpty() || !Data || Size == 0 || Count == 0
        || Type == EMaterialParameterType::Texture2D)
        return false;

    for (int32_t Index = NamedTextureValues.Num() - 1; Index >= 0; --Index)
        if (NamedTextureValues[Index].Name == Name)
            NamedTextureValues.RemoveAt(Index);

    for (FMaterialNamedUniformValue& Value : NamedUniformValues)
    {
        if (Value.Name != Name)
            continue;

        Value.Type = Type;
        Value.Count = Count;
        Value.Data.Empty();
        const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
        for (uint32_t Index = 0; Index < Size; ++Index)
            Value.Data.Add(Bytes[Index]);
        InvalidateNamedBindingCache();
        return true;
    }

    FMaterialNamedUniformValue& Value = NamedUniformValues.Emplace();
    Value.Name = Name;
    Value.Type = Type;
    Value.Count = Count;
    const uint8_t* Bytes = static_cast<const uint8_t*>(Data);
    for (uint32_t Index = 0; Index < Size; ++Index)
        Value.Data.Add(Bytes[Index]);
    InvalidateNamedBindingCache();
    return true;
}

void FMaterial::SetTexture(
    const FString& Name,
    const TSharedPtr<FTexture>& Texture)
{
    if (Name.IsEmpty())
        return;

    for (int32_t Index = NamedUniformValues.Num() - 1; Index >= 0; --Index)
        if (NamedUniformValues[Index].Name == Name)
            NamedUniformValues.RemoveAt(Index);

    for (FMaterialNamedTextureValue& Value : NamedTextureValues)
    {
        if (Value.Name == Name)
        {
            Value.Texture = Texture;
            InvalidateNamedBindingCache();
            return;
        }
    }

    FMaterialNamedTextureValue& Value = NamedTextureValues.Emplace();
    Value.Name = Name;
    Value.Texture = Texture;
    InvalidateNamedBindingCache();
}

void FMaterial::SetTexture(
    uint8_t Stage,
    const FShaderUniform& Sampler,
    const TSharedPtr<FTexture>& Texture)
{
    if (!Sampler.IsValid())
        return;

    for (FDrawTextureBinding& Binding : TextureBindings)
    {
        if (Binding.Stage == Stage
            && Binding.SamplerUniform.GetDesc().Name == Sampler.GetDesc().Name)
        {
            Binding.SamplerUniform = Sampler;
            Binding.Texture = Texture;
            return;
        }
    }

    FDrawTextureBinding& Binding = TextureBindings.Emplace();
    Binding.Stage = Stage;
    Binding.SamplerUniform = Sampler;
    Binding.Texture = Texture;
}

void FMaterial::ClearParameters()
{
    UniformValues.Empty();
    NamedUniformValues.Empty();
    TextureBindings.Empty();
    NamedTextureValues.Empty();
    InvalidateNamedBindingCache();
}

bool FMaterial::HasSameParameters(const FMaterial& Other) const
{
    if (!(PipelineState == Other.PipelineState)
        || UniformValues.Num() != Other.UniformValues.Num()
        || NamedUniformValues.Num() != Other.NamedUniformValues.Num()
        || TextureBindings.Num() != Other.TextureBindings.Num()
        || NamedTextureValues.Num() != Other.NamedTextureValues.Num())
        return false;

    for (int32_t Index = 0; Index < UniformValues.Num(); ++Index)
    {
        const FMaterialUniformValue& A = UniformValues[Index];
        const FMaterialUniformValue& B = Other.UniformValues[Index];
        if (A.Uniform.GetDesc().Name != B.Uniform.GetDesc().Name
            || A.Count != B.Count || A.Data.Num() != B.Data.Num())
            return false;
        for (int32_t ByteIndex = 0; ByteIndex < A.Data.Num(); ++ByteIndex)
            if (A.Data[ByteIndex] != B.Data[ByteIndex])
                return false;
    }

    for (int32_t Index = 0; Index < NamedUniformValues.Num(); ++Index)
    {
        const FMaterialNamedUniformValue& A = NamedUniformValues[Index];
        const FMaterialNamedUniformValue& B = Other.NamedUniformValues[Index];
        if (A.Name != B.Name || A.Type != B.Type
            || A.Count != B.Count || A.Data.Num() != B.Data.Num())
            return false;
        for (int32_t ByteIndex = 0; ByteIndex < A.Data.Num(); ++ByteIndex)
            if (A.Data[ByteIndex] != B.Data[ByteIndex])
                return false;
    }

    for (int32_t Index = 0; Index < TextureBindings.Num(); ++Index)
    {
        const FDrawTextureBinding& A = TextureBindings[Index];
        const FDrawTextureBinding& B = Other.TextureBindings[Index];
        if (A.Stage != B.Stage
            || A.SamplerUniform.GetDesc().Name != B.SamplerUniform.GetDesc().Name
            || A.Texture.Get() != B.Texture.Get())
            return false;
        if (A.Texture.IsValid() && A.Texture->GetGeneration() != B.Texture->GetGeneration())
            return false;
    }
    for (int32_t Index = 0; Index < NamedTextureValues.Num(); ++Index)
    {
        const FMaterialNamedTextureValue& A = NamedTextureValues[Index];
        const FMaterialNamedTextureValue& B = Other.NamedTextureValues[Index];
        if (A.Name != B.Name || A.Texture.Get() != B.Texture.Get())
            return false;
        if (A.Texture.IsValid()
            && A.Texture->GetGeneration() != B.Texture->GetGeneration())
            return false;
    }
    return true;
}

uint64_t FMaterial::GetBatchingHash() const
{
    uint64_t Hash = MaterialBatchHashOffset;

    // Match the renderer's resolution path: a valid explicit program wins;
    // otherwise the material source hash identifies the cached program request.
    const bool bHasResolvedProgram = Program.IsValid() && Program->IsValid();
    MixMaterialHashInteger(Hash, bHasResolvedProgram
        ? reinterpret_cast<std::uintptr_t>(Program.Get()) : 0);
    MixMaterialHashInteger(Hash, bHasResolvedProgram ? 0 : ShaderSourceHash);
    MixMaterialHashPipelineState(Hash, PipelineState);

    MixMaterialHashInteger(Hash, static_cast<uint64_t>(UniformValues.Num()));
    for (const FMaterialUniformValue& Value : UniformValues)
    {
        MixMaterialHashString(Hash, Value.Uniform.GetDesc().Name);
        MixMaterialHashInteger(Hash, Value.Count);
        MixMaterialHashBytes(Hash, Value.Data);
    }

    MixMaterialHashInteger(Hash, static_cast<uint64_t>(NamedUniformValues.Num()));
    for (const FMaterialNamedUniformValue& Value : NamedUniformValues)
    {
        MixMaterialHashString(Hash, Value.Name);
        MixMaterialHashInteger(Hash, static_cast<uint64_t>(Value.Type));
        MixMaterialHashInteger(Hash, Value.Count);
        MixMaterialHashBytes(Hash, Value.Data);
    }

    MixMaterialHashInteger(Hash, static_cast<uint64_t>(TextureBindings.Num()));
    for (const FDrawTextureBinding& Binding : TextureBindings)
    {
        MixMaterialHashInteger(Hash, Binding.Stage);
        MixMaterialHashString(Hash, Binding.SamplerUniform.GetDesc().Name);
        MixMaterialHashInteger(Hash, reinterpret_cast<std::uintptr_t>(Binding.Texture.Get()));
        MixMaterialHashInteger(Hash, Binding.Texture.IsValid()
            ? Binding.Texture->GetGeneration() : 0);
    }

    MixMaterialHashInteger(Hash, static_cast<uint64_t>(NamedTextureValues.Num()));
    for (const FMaterialNamedTextureValue& Value : NamedTextureValues)
    {
        MixMaterialHashString(Hash, Value.Name);
        MixMaterialHashInteger(Hash, reinterpret_cast<std::uintptr_t>(Value.Texture.Get()));
        MixMaterialHashInteger(Hash, Value.Texture.IsValid()
            ? Value.Texture->GetGeneration() : 0);
    }

    // Reserve zero as an obvious "no material fingerprint" sentinel.
    return Hash == 0 ? 1 : Hash;
}

bool FMaterial::HasSameSnapshot(const FMaterial& Other) const
{
    return Program.Get() == Other.Program.Get()
        && ShaderSourceHash == Other.ShaderSourceHash
        && AreMaterialShaderSourcesEqual(ShaderSource, Other.ShaderSource)
        && HasSameParameters(Other);
}

bool FMaterial::HasSameTextureResources(const FMaterial& Other) const
{
    if (TextureBindings.Num() != Other.TextureBindings.Num()
        || NamedTextureValues.Num() != Other.NamedTextureValues.Num())
    {
        return false;
    }

    for (int32_t Index = 0; Index < TextureBindings.Num(); ++Index)
    {
        const FDrawTextureBinding& A = TextureBindings[Index];
        const FDrawTextureBinding& B = Other.TextureBindings[Index];
        if (A.Stage != B.Stage
            || A.SamplerUniform.GetDesc().Name != B.SamplerUniform.GetDesc().Name
            || A.Texture.Get() != B.Texture.Get())
        {
            return false;
        }
        if (A.Texture.IsValid()
            && A.Texture->GetGeneration() != B.Texture->GetGeneration())
        {
            return false;
        }
    }

    for (int32_t Index = 0; Index < NamedTextureValues.Num(); ++Index)
    {
        const FMaterialNamedTextureValue& A = NamedTextureValues[Index];
        const FMaterialNamedTextureValue& B = Other.NamedTextureValues[Index];
        if (A.Name != B.Name || A.Texture.Get() != B.Texture.Get())
            return false;
        if (A.Texture.IsValid()
            && A.Texture->GetGeneration() != B.Texture->GetGeneration())
        {
            return false;
        }
    }
    return true;
}

bool FMaterial::Apply(FDrawPacket& Packet) const
{
    return Apply(Packet, Program);
}

bool FMaterial::Apply(
    FDrawPacket& Packet,
    const TSharedPtr<FShaderProgram>& ResolvedProgram) const
{
    if (!ResolvedProgram.IsValid() || !ResolvedProgram->IsValid()
        || ResolvedProgram->IsCompute())
    {
        return false;
    }

    if (!ResolveNamedBindings(*ResolvedProgram, ResolvedProgram))
        return false;

    Packet.Program = ResolvedProgram;
    Packet.PipelineState = PipelineState;

    for (const FMaterialUniformValue& Value : UniformValues)
        Packet.SetUniformData(Value.Uniform, Value.Data.GetData(),
            static_cast<uint32_t>(Value.Data.Num()), Value.Count);
    if (!ApplyNamedUniformValues(Packet, NamedUniformValues, ResolvedNamedUniforms))
        return false;

    // A scene primitive may already provide borrowed per-object textures. Once
    // the material adds its own bindings the packet must own the combined list;
    // AddTextureBinding clears the borrowed view, so preserve it first.
    if (Packet.BorrowedTextureBindings)
    {
        const TArray<FDrawTextureBinding>& Borrowed = *Packet.BorrowedTextureBindings;
        for (const FDrawTextureBinding& Binding : Borrowed)
            Packet.TextureBindings.Add(Binding);
        Packet.BorrowedTextureBindings = nullptr;
    }

    for (const FDrawTextureBinding& Binding : TextureBindings)
        Packet.AddTextureBinding(Binding.Stage, Binding.SamplerUniform, Binding.Texture);
    if (!ApplyNamedTextureValues(Packet, NamedTextureValues, ResolvedNamedTextures))
        return false;

    return true;
}

bool FMaterial::Apply(FDrawPacket& Packet, FShaderProgram& ResolvedProgram) const
{
    // Without an explicit scene-snapshot lifetime guarantee, packet texture
    // bindings remain owning shared references.
    return Apply(Packet, ResolvedProgram, TSharedPtr<FShaderProgram>());
}

bool FMaterial::Apply(
    FDrawPacket& Packet,
    FShaderProgram& ResolvedProgram,
    const TSharedPtr<FShaderProgram>& ProgramOwner) const
{
    if (!ResolvedProgram.IsValid() || ResolvedProgram.IsCompute())
        return false;

    const bool bCanBorrowResources =
        ProgramOwner.IsValid() && ProgramOwner.Get() == &ResolvedProgram;
    if (!ResolveNamedBindings(ResolvedProgram, ProgramOwner))
        return false;

    Packet.BorrowProgram(ResolvedProgram);
    Packet.PipelineState = PipelineState;

    for (const FMaterialUniformValue& Value : UniformValues)
        Packet.SetUniformData(Value.Uniform, Value.Data.GetData(),
            static_cast<uint32_t>(Value.Data.Num()), Value.Count);
    if (!ApplyNamedUniformValues(Packet, NamedUniformValues, ResolvedNamedUniforms))
        return false;

    if (Packet.BorrowedTextureBindings)
    {
        const TArray<FDrawTextureBinding>& Borrowed = *Packet.BorrowedTextureBindings;
        for (const FDrawTextureBinding& Binding : Borrowed)
            Packet.TextureBindings.Add(Binding);
        Packet.BorrowedTextureBindings = nullptr;
    }

    for (const FDrawTextureBinding& Binding : TextureBindings)
    {
        if (!Binding.Texture.IsValid() || !Binding.Texture->IsValid())
            continue;
        if (bCanBorrowResources)
        {
            Packet.AddBorrowedTextureBinding(
                Binding.Stage, Binding.SamplerUniform, *Binding.Texture);
        }
        else
        {
            Packet.AddTextureBinding(Binding.Stage, Binding.SamplerUniform, Binding.Texture);
        }
    }

    if (bCanBorrowResources)
    {
        if (!ApplyNamedTextureValuesBorrowed(
                Packet, NamedTextureValues, ResolvedNamedTextures))
            return false;
    }
    else if (!ApplyNamedTextureValues(
            Packet, NamedTextureValues, ResolvedNamedTextures))
    {
        return false;
    }

    return true;
}

bool FMaterial::Apply(FRenderPass& Pass, FShaderProgram& ResolvedProgram) const
{
    if (!ResolvedProgram.IsValid() || ResolvedProgram.IsCompute())
        return false;

    const TSharedPtr<FShaderProgram> ProgramOwner =
        Program.IsValid() && Program.Get() == &ResolvedProgram
            ? Program : TSharedPtr<FShaderProgram>();
    if (!ResolveNamedBindings(ResolvedProgram, ProgramOwner))
        return false;

    Pass.SetPipelineState(PipelineState);
    if (!Pass.BindProgram(ResolvedProgram))
        return false;

    for (const FMaterialUniformValue& Value : UniformValues)
    {
        if (!Pass.SetUniform(Value.Uniform, Value.Data.GetData(), Value.Count))
            return false;
    }
    if (!ApplyNamedUniformValues(Pass, NamedUniformValues, ResolvedNamedUniforms))
        return false;

    for (const FDrawTextureBinding& Binding : TextureBindings)
    {
        if (!Binding.Texture.IsValid() || !Binding.Texture->IsValid()
            || !Pass.BindTexture(Binding.Stage, Binding.SamplerUniform, Binding.Texture))
        {
            return false;
        }
    }
    if (!ApplyNamedTextureValues(Pass, NamedTextureValues, ResolvedNamedTextures))
        return false;

    return true;
}
