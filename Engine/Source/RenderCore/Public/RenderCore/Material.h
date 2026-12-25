#pragma once

#include "RenderCoreAPI.h"
#include "RenderCore/DrawPacket.h"
#include "RenderCore/RenderState.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "Templates/SmartPointer.h"

#include <cstdint>

// Renderer-facing material state. This type deliberately contains no RObject,
// asset-manager or Engine dependency: the Engine resolves authored assets into
// this backend-neutral runtime representation.
struct FMaterialUniformValue
{
    FShaderUniform Uniform;
    TArray<uint8_t> Data;
    uint16_t Count = 1;
};

enum class EMaterialParameterType : uint8_t
{
    Float,
    Float2,
    Float3,
    Float4,
    Int,
    Int2,
    Int3,
    Int4,
    UInt,
    UInt2,
    UInt3,
    UInt4,
    Texture2D
};

struct FMaterialNamedUniformValue
{
    FString Name;
    EMaterialParameterType Type = EMaterialParameterType::Float;
    TArray<uint8_t> Data;
    uint16_t Count = 1;
};

struct FMaterialNamedTextureValue
{
    FString Name;
    TSharedPtr<FTexture> Texture;
};

struct FMaterialResolvedUniformBinding
{
    FShaderUniform Uniform;
    const FShaderProgramParameter* Parameter = nullptr;
    uint32_t UploadSize = 0;
};

struct FMaterialResolvedTextureBinding
{
    FShaderUniform Sampler;
    const FShaderProgramParameter* Parameter = nullptr;
};

class FRenderPass;
class FShaderProgram;

class RenderCore_API FMaterial
{
public:
    FMaterial() = default;

    void SetProgram(const TSharedPtr<FShaderProgram>& InProgram)
    {
        if (Program.Get() != InProgram.Get())
        {
            Program = InProgram;
            InvalidateNamedBindingCache();
        }
    }
    void SetShaderSource(const FShaderProgramSourceDesc& InSource);
    void SetPipelineState(const FRenderPipelineState& InState) { PipelineState = InState; }

    const TSharedPtr<FShaderProgram>& GetProgram() const { return Program; }
    const FShaderProgramSourceDesc& GetShaderSource() const { return ShaderSource; }
    uint64_t GetShaderSourceHash() const { return ShaderSourceHash; }
    const FRenderPipelineState& GetPipelineState() const { return PipelineState; }

    void SetUniformData(const FShaderUniform& Uniform, const void* Data, uint32_t Size, uint16_t Count = 1);
    bool SetUniformData(
        const FString& Name, EMaterialParameterType Type,
        const void* Data, uint32_t Size, uint16_t Count = 1);
    void SetTexture(uint8_t Stage, const FShaderUniform& Sampler, const TSharedPtr<FTexture>& Texture);
    void SetTexture(const FString& Name, const TSharedPtr<FTexture>& Texture);
    void ClearParameters();
    bool HasSameParameters(const FMaterial& Other) const;
    // Content fingerprint for scene ordering. Equal parameter snapshots produce equal hashes;
    // callers must still use HasSameParameters() to confirm compatibility.
    uint64_t GetBatchingHash() const;
    bool HasSameSnapshot(const FMaterial& Other) const;
    bool HasSameTextureResources(const FMaterial& Other) const;

    // Applies the material's immutable-for-this-draw snapshot to a reusable
    // packet. Geometry and per-object/per-view uniforms remain the caller's job.
    bool Apply(FDrawPacket& Packet) const;
    bool Apply(FDrawPacket& Packet, const TSharedPtr<FShaderProgram>& ResolvedProgram) const;
    bool Apply(FDrawPacket& Packet, FShaderProgram& ResolvedProgram) const;
    // Scene-only fast path: ProgramOwner must match ResolvedProgram, and the caller
    // must retain this material snapshot through the scene's graphics retirement fence.
    bool Apply(FDrawPacket& Packet, FShaderProgram& ResolvedProgram,
        const TSharedPtr<FShaderProgram>& ProgramOwner) const;

    // Applies the same material state to a specialized pass-based draw path.
    // The caller retains reference-bound resources through the pass frame fence.
    bool Apply(FRenderPass& Pass, FShaderProgram& ResolvedProgram) const;

private:
    bool ResolveNamedBindings(
        FShaderProgram& ResolvedProgram,
        const TSharedPtr<FShaderProgram>& ProgramOwner = TSharedPtr<FShaderProgram>()) const;
    void InvalidateNamedBindingCache();

    TSharedPtr<FShaderProgram> Program;
    FShaderProgramSourceDesc ShaderSource;
    // Computed when the immutable source descriptor is assigned, not per draw.
    uint64_t ShaderSourceHash = 0;
    FRenderPipelineState PipelineState;
    TArray<FMaterialUniformValue> UniformValues;
    TArray<FMaterialNamedUniformValue> NamedUniformValues;
    TArray<FDrawTextureBinding> TextureBindings;
    TArray<FMaterialNamedTextureValue> NamedTextureValues;

    uint64_t ParameterRevision = 1;
    mutable const FShaderProgram* CachedProgram = nullptr;
    // The reflection handles below contain program-local parameter pointers.
    // Keep their owner alive whenever this cache is reused across frames.
    mutable TSharedPtr<FShaderProgram> CachedProgramOwner;
    mutable uint64_t CachedProgramParameterVersion = 0;
    mutable uint64_t CachedParameterRevision = 0;
    mutable bool bResolvedNamedBindingsValid = false;
    mutable TArray<FMaterialResolvedUniformBinding> ResolvedNamedUniforms;
    mutable TArray<FMaterialResolvedTextureBinding> ResolvedNamedTextures;
};
