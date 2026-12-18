#include "BGFX/BGFXDevice.h"

#include "Core.h"
#include "BGFX/BGFXShaderCompiler.h"

#include <bgfx/bgfx.h>

#include <algorithm>
#include <cstdint>

namespace
{
    constexpr uint16_t MaxBGFXViewCount = 256;
    constexpr uint32_t MaxBGFXDimension = 16384;

    uint32_t ToBGFXClearColor(const FRHIColor& Color)
    {
        auto Channel = [](float Value)
        {
            const float Clamped = std::min(std::max(Value, 0.0f), 1.0f);
            return static_cast<uint32_t>(Clamped * 255.0f + 0.5f);
        };

        // BGFX packs clear colors as 0xRRGGBBAA.
        return (Channel(Color.R) << 24)
            | (Channel(Color.G) << 16)
            | (Channel(Color.B) << 8)
            | Channel(Color.A);
    }

    bgfx::TextureFormat::Enum ToBGFXFormat(ERHIFormat Format, bool bDepth)
    {
        switch (Format)
        {
        case ERHIFormat::BGRA8Unorm: return bgfx::TextureFormat::BGRA8;
        case ERHIFormat::RGBA8Unorm: return bgfx::TextureFormat::RGBA8;
        case ERHIFormat::RGBA8Srgb: return bgfx::TextureFormat::RGBA8; // sRGB swap-chain flag is separate in BGFX.
        case ERHIFormat::RGBA16Float: return bgfx::TextureFormat::RGBA16F;
        case ERHIFormat::RGBA32Float: return bgfx::TextureFormat::RGBA32F;
        case ERHIFormat::D24S8: return bgfx::TextureFormat::D24S8;
        case ERHIFormat::D32Float: return bgfx::TextureFormat::D32F;
        case ERHIFormat::Unknown:
        default: return bDepth ? bgfx::TextureFormat::D24S8 : bgfx::TextureFormat::RGBA8;
        }
    }

    bool ResolveBGFXRenderer(ERHIGraphicsAPI RequestedAPI, bgfx::RendererType::Enum& OutRenderer)
    {
        bgfx::RendererType::Enum Supported[16]{};
        const uint8_t SupportedCount = bgfx::getSupportedRenderers(
            static_cast<uint8_t>(sizeof(Supported) / sizeof(Supported[0])), Supported);

        TELOS_LOG(LogCore, Info, "[RHI/BGFX] BGFX reports {} supported renderer(s).",
            static_cast<uint32_t>(SupportedCount));
        for (uint8_t Index = 0; Index < SupportedCount; ++Index)
        {
            TELOS_LOG(LogCore, Info, "[RHI/BGFX] Supported renderer[{}]: {} ({})",
                static_cast<uint32_t>(Index),
                bgfx::getRendererName(Supported[Index]),
                static_cast<uint32_t>(Supported[Index]));
        }

        auto ToRenderer = [](ERHIGraphicsAPI API) -> bgfx::RendererType::Enum
        {
            switch (API)
            {
            case ERHIGraphicsAPI::Vulkan: return bgfx::RendererType::Vulkan;
            case ERHIGraphicsAPI::Direct3D11: return bgfx::RendererType::Direct3D11;
            case ERHIGraphicsAPI::Direct3D12: return bgfx::RendererType::Direct3D12;
            case ERHIGraphicsAPI::Metal: return bgfx::RendererType::Metal;
            case ERHIGraphicsAPI::OpenGL: return bgfx::RendererType::OpenGL;
            case ERHIGraphicsAPI::OpenGLES: return bgfx::RendererType::OpenGLES;
            case ERHIGraphicsAPI::Default: break;
            }
            return bgfx::RendererType::Count;
        };

        if (RequestedAPI != ERHIGraphicsAPI::Default)
        {
            const bgfx::RendererType::Enum RequestedRenderer = ToRenderer(RequestedAPI);
            for (uint8_t Index = 0; Index < SupportedCount; ++Index)
            {
                if (Supported[Index] == RequestedRenderer)
                {
                    OutRenderer = RequestedRenderer;
                    return true;
                }
            }

            TELOS_LOG(LogCore, Error,
                "[RHI] Requested graphics API is not supported by this platform or BGFX build.");
            return false;
        }

#if defined(_WIN32)
        constexpr ERHIGraphicsAPI PreferredAPIs[] = {
            ERHIGraphicsAPI::Direct3D12, ERHIGraphicsAPI::Direct3D11,
            ERHIGraphicsAPI::Vulkan, ERHIGraphicsAPI::OpenGL
        };
#elif defined(__APPLE__)
        constexpr ERHIGraphicsAPI PreferredAPIs[] = {
            ERHIGraphicsAPI::Metal, ERHIGraphicsAPI::Vulkan, ERHIGraphicsAPI::OpenGL
        };
#elif defined(__ANDROID__)
        constexpr ERHIGraphicsAPI PreferredAPIs[] = {
            ERHIGraphicsAPI::Vulkan, ERHIGraphicsAPI::OpenGLES, ERHIGraphicsAPI::OpenGL
        };
#else
        constexpr ERHIGraphicsAPI PreferredAPIs[] = {
            ERHIGraphicsAPI::Vulkan, ERHIGraphicsAPI::OpenGL, ERHIGraphicsAPI::OpenGLES
        };
#endif

        for (ERHIGraphicsAPI API : PreferredAPIs)
        {
            const bgfx::RendererType::Enum Candidate = ToRenderer(API);
            for (uint8_t Index = 0; Index < SupportedCount; ++Index)
            {
                if (Supported[Index] == Candidate)
                {
                    OutRenderer = Candidate;
                    return true;
                }
            }
        }

        TELOS_LOG(LogCore, Error, "[RHI] No supported graphics API was found for this platform.");
        return false;
    }

    void ConfigureSwapChain(bgfx::SwapChain& SwapChain, const FRHIRenderTargetDesc& Desc)
    {
        SwapChain.nwh = reinterpret_cast<void*>(Desc.Window.Window);
        SwapChain.ndt = reinterpret_cast<void*>(Desc.Window.Display);
        SwapChain.width = Desc.Width;
        SwapChain.height = Desc.Height;
        SwapChain.formatColor = ToBGFXFormat(Desc.ColorFormat, false);
        SwapChain.formatDepthStencil = ToBGFXFormat(Desc.DepthFormat, true);
        SwapChain.flags = Desc.ColorFormat == ERHIFormat::RGBA8Srgb
            ? BGFX_SWAP_CHAIN_SRGB_BACKBUFFER
            : BGFX_SWAP_CHAIN_NONE;
    }

    bgfx::NativeWindowHandleType::Enum ToBGFXWindowHandleType(ENativeWindowKind Kind)
    {
        return Kind == ENativeWindowKind::Wayland
            ? bgfx::NativeWindowHandleType::Wayland
            : bgfx::NativeWindowHandleType::Default;
    }

    uint64_t ToBGFXTextureFlags(const FRHITextureDesc& Desc)
    {
        uint64_t Flags = BGFX_TEXTURE_NONE | BGFX_SAMPLER_NONE;

        if (Desc.IsRenderTarget())
        {
            Flags |= BGFX_TEXTURE_RT;
        }

        if (Desc.Usage == ERHITextureUsage::DepthStencil)
        {
            Flags |= BGFX_TEXTURE_RT;
        }

        if (Desc.Usage == ERHITextureUsage::Storage)
        {
            Flags |= BGFX_TEXTURE_COMPUTE_WRITE;
        }

        if (Desc.Format == ERHIFormat::RGBA8Srgb)
        {
            Flags |= BGFX_TEXTURE_SRGB;
        }

        return Flags;
    }
}

namespace
{
    uint32_t GetTextureFormatByteSize(ERHIFormat Format)
    {
        switch (Format)
        {
        case ERHIFormat::RGBA16Float: return 8;
        case ERHIFormat::RGBA32Float: return 16;
        case ERHIFormat::D24S8:
        case ERHIFormat::D32Float:
        case ERHIFormat::BGRA8Unorm:
        case ERHIFormat::RGBA8Unorm:
        case ERHIFormat::RGBA8Srgb:
        default:
            return 4;
        }
    }
}

// ==============================================================================
// BGFX texture.
//
// Device-created textures own their handle. Render-target attachments wrap the
// framebuffer-owned handle and are non-owning; their lifetime is bounded by the
// target that created them.
// ==============================================================================
class FBGFXTexture final : public IRHITexture
{
public:
    FBGFXTexture(const FRHITextureDesc& InDesc, bgfx::TextureHandle InHandle, bool bInOwnsHandle)
        : Desc(InDesc)
        , Handle(InHandle)
        , bOwnsHandle(bInOwnsHandle)
    {
    }

    ~FBGFXTexture() override
    {
        if (bOwnsHandle && bgfx::isValid(Handle))
        {
            bgfx::destroy(Handle);
            Handle = BGFX_INVALID_HANDLE;
        }
    }

    const FRHITextureDesc& GetDesc() const override { return Desc; }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bool Update(uint8_t Mip, uint16_t X, uint16_t Y, uint16_t Width, uint16_t Height,
        const void* Data, uint32_t DataSize) override
    {
        if (!bOwnsHandle || !IsValid() || !Data || Width == 0 || Height == 0
            || Mip >= Desc.NumMips || Mip >= 32)
            return false;
        const uint32_t MipWidth = std::max(1u, Desc.Width >> Mip);
        const uint32_t MipHeight = std::max(1u, Desc.Height >> Mip);
        if (static_cast<uint32_t>(X) + Width > MipWidth
            || static_cast<uint32_t>(Y) + Height > MipHeight
            || DataSize != static_cast<uint32_t>(Width) * Height * GetTextureFormatByteSize(Desc.Format))
            return false;
        bgfx::updateTexture2D(Handle, 0, Mip, X, Y, Width, Height, bgfx::copy(Data, DataSize));
        return true;
    }
    bgfx::TextureHandle GetHandle() const { return Handle; }

private:
    FRHITextureDesc Desc;
    bgfx::TextureHandle Handle = BGFX_INVALID_HANDLE;
    bool bOwnsHandle = false;
};



class FBGFXUniform final : public IRHIUniform
{
public:
    FBGFXUniform(const FRHIUniformDesc& InDesc, bgfx::UniformHandle InHandle)
        : Desc(InDesc), Handle(InHandle) {}
    ~FBGFXUniform() override { if (bgfx::isValid(Handle)) bgfx::destroy(Handle); }
    const FRHIUniformDesc& GetDesc() const override { return Desc; }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bgfx::UniformHandle GetHandle() const { return Handle; }
private:
    FRHIUniformDesc Desc;
    bgfx::UniformHandle Handle = BGFX_INVALID_HANDLE;
};

class FBGFXVertexBuffer final : public IRHIVertexBuffer
{
public:
    FBGFXVertexBuffer(const FRHIVertexBufferDesc& InDesc, bgfx::VertexBufferHandle InHandle)
        : Desc(InDesc), Handle(InHandle) {}
    ~FBGFXVertexBuffer() override { if (bgfx::isValid(Handle)) bgfx::destroy(Handle); }
    const FRHIVertexBufferDesc& GetDesc() const override { return Desc; }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bgfx::VertexBufferHandle GetHandle() const { return Handle; }
private:
    FRHIVertexBufferDesc Desc;
    bgfx::VertexBufferHandle Handle = BGFX_INVALID_HANDLE;
};

class FBGFXIndexBuffer final : public IRHIIndexBuffer
{
public:
    FBGFXIndexBuffer(const FRHIIndexBufferDesc& InDesc, bgfx::IndexBufferHandle InHandle)
        : Desc(InDesc), Handle(InHandle) {}
    ~FBGFXIndexBuffer() override { if (bgfx::isValid(Handle)) bgfx::destroy(Handle); }
    const FRHIIndexBufferDesc& GetDesc() const override { return Desc; }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bgfx::IndexBufferHandle GetHandle() const { return Handle; }
private:
    FRHIIndexBufferDesc Desc;
    bgfx::IndexBufferHandle Handle = BGFX_INVALID_HANDLE;
};

class FBGFXStorageBuffer final : public IRHIStorageBuffer
{
public:
    FBGFXStorageBuffer(const FRHIStorageBufferDesc& InDesc, bgfx::DynamicVertexBufferHandle InHandle)
        : Desc(InDesc), Handle(InHandle) {}
    ~FBGFXStorageBuffer() override
    {
        if (bgfx::isValid(Handle))
            bgfx::destroy(Handle);
    }
    const FRHIStorageBufferDesc& GetDesc() const override { return Desc; }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bgfx::DynamicVertexBufferHandle GetHandle() const { return Handle; }

    bool Update(uint32_t Offset, const void* Data, uint32_t Size) override
    {
        // BGFX forbids CPU updates for buffers carrying COMPUTE_WRITE. A read-only
        // compute buffer can still be populated/refreshed by the CPU.
        if (!IsValid() || Desc.Access != ERHIAccess::Read || !Data || Size == 0
            || (Offset % sizeof(uint32_t)) != 0 || (Size % sizeof(uint32_t)) != 0
            || static_cast<uint64_t>(Offset) + Size > Desc.Size)
            return false;

        bgfx::update(Handle, Offset / sizeof(uint32_t), bgfx::copy(Data, Size));
        return true;
    }

    bool Readback(uint32_t Offset, void* Data, uint32_t Size) override
    {
        if (!IsValid() || !Data || Size == 0
            || (Offset % sizeof(uint32_t)) != 0 || (Size % sizeof(uint32_t)) != 0
            || static_cast<uint64_t>(Offset) + Size > Desc.Size
            || !bgfx::getCaps())
            return false;

        bgfx::BufferRegion Region;
        Region.init(bgfx::BufferHandle(Handle), Offset, Size);
        const uint32_t ReadyFrame = bgfx::read(Region, Data);

        // bgfx::read() writes into caller-owned memory when ReadyFrame is reached.
        // Advancing frames here deliberately makes this operation blocking; the
        // public contract warns callers not to use it in the render loop.
        while (static_cast<int32_t>(bgfx::frame() - ReadyFrame) < 0)
        {
        }

        return true;
    }

private:
    FRHIStorageBufferDesc Desc;
    bgfx::DynamicVertexBufferHandle Handle = BGFX_INVALID_HANDLE;
};

class FBGFXShaderProgram final : public IRHIShaderProgram
{
public:
    explicit FBGFXShaderProgram(bgfx::ProgramHandle InHandle) : Handle(InHandle) {}
    ~FBGFXShaderProgram() override { if (bgfx::isValid(Handle)) bgfx::destroy(Handle); }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bgfx::ProgramHandle GetHandle() const { return Handle; }
private:
    bgfx::ProgramHandle Handle = BGFX_INVALID_HANDLE;
};

class FBGFXComputeShaderProgram final : public IRHIComputeShaderProgram
{
public:
    explicit FBGFXComputeShaderProgram(bgfx::ProgramHandle InHandle) : Handle(InHandle) {}
    ~FBGFXComputeShaderProgram() override { if (bgfx::isValid(Handle)) bgfx::destroy(Handle); }
    bool IsValid() const override { return bgfx::isValid(Handle); }
    bgfx::ProgramHandle GetHandle() const { return Handle; }
private:
    bgfx::ProgramHandle Handle = BGFX_INVALID_HANDLE;
};

class FBGFXDevice;

class FBGFXComputePass final : public IRHIComputePass
{
public:
    FBGFXComputePass(FBGFXDevice& InOwner, bgfx::ViewId InViewId, const char* DebugName);
    ~FBGFXComputePass() override;

    bool Begin() override;
    bool BindProgram(IRHIComputeShaderProgram& Program) override;
    bool BindStorageBuffer(uint8_t Binding, IRHIStorageBuffer& Buffer, ERHIAccess Access) override;
    bool BindStorageTexture(uint8_t Binding, IRHITexture& Texture, ERHIAccess Access) override;
    bool SetUniform(IRHIUniform& Uniform, const void* Data, uint16_t Count = 1) override;
    bool BindTexture(uint8_t Stage, IRHIUniform& Sampler, IRHITexture& Texture) override;
    bool Dispatch(uint32_t GroupCountX, uint32_t GroupCountY, uint32_t GroupCountZ) override;
    void End() override;

    bgfx::ViewId GetViewId() const { return ViewId; }

private:
    struct FStorageBinding
    {
        uint8_t Stage = 0;
        bgfx::DynamicVertexBufferHandle Handle = BGFX_INVALID_HANDLE;
        ERHIAccess Access = ERHIAccess::Read;
    };

    struct FTextureBinding
    {
        uint8_t Stage = 0;
        bgfx::TextureHandle Handle = BGFX_INVALID_HANDLE;
        ERHIAccess Access = ERHIAccess::Read;
    };

    FBGFXDevice& Owner;
    bgfx::ViewId ViewId = bgfx::kInvalidHandle;
    bgfx::ProgramHandle BoundProgram = BGFX_INVALID_HANDLE;
    TArray<FStorageBinding> StorageBindings;
    TArray<FTextureBinding> TextureBindings;
    bool bActive = false;
};


class FBGFXRenderTarget final : public IRHIRenderTarget
{
public:
    FBGFXRenderTarget(FBGFXDevice& InOwner, const FRHIRenderTargetDesc& InDesc, bool bInMainSwapChain);
    ~FBGFXRenderTarget() override;

    const FRHIRenderTargetDesc& GetDesc() const override { return Desc; }
    bool IsWindowTarget() const override { return Desc.Kind == ERHIRenderTargetKind::Window; }
    bool IsValid() const override;
    bool Resize(uint32_t Width, uint32_t Height) override;

    IRHITexture* GetColorTexture() override { return ColorTextureView.Get(); }
    IRHITexture* GetDepthTexture() override { return DepthTextureView.Get(); }

    bgfx::FrameBufferHandle GetFrameBuffer() const { return FrameBuffer; }
    bool IsMainSwapChain() const { return bMainSwapChain; }

private:
    friend class FBGFXDevice;

    bool CreateOffscreenResources();
    void DestroyOffscreenResources();
    void RefreshTextureViews();

    FBGFXDevice& Owner;
    FRHIRenderTargetDesc Desc;
    bool bMainSwapChain = false;
    bgfx::FrameBufferHandle FrameBuffer = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle ColorTexture = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle DepthTexture = BGFX_INVALID_HANDLE;
    TUniquePtr<FBGFXTexture> ColorTextureView;
    TUniquePtr<FBGFXTexture> DepthTextureView;
};

class FBGFXPass final : public IRHIPass
{
public:
    FBGFXPass(FBGFXDevice& InOwner, bgfx::ViewId InViewId, const char* DebugName);
    ~FBGFXPass() override;

    void Begin(IRHIRenderTarget& Target, const FRHIRect& Viewport) override;
    void SetClearColor(const FRHIColor& Color) override;
    void Clear() override;
    void SetPipelineState(const FRHIPipelineState& State) override;
    void BindProgram(IRHIShaderProgram& Program) override;
    void BindVertexBuffer(IRHIVertexBuffer& Buffer) override;
    void BindIndexBuffer(IRHIIndexBuffer& Buffer) override;
    void BindTexture(uint8_t Stage, IRHIUniform& Sampler, IRHITexture& Texture) override;
    void SetUniform(IRHIUniform& Uniform, const void* Data, uint16_t Count) override;
    void Draw(uint32_t VertexCount, uint32_t FirstVertex) override;
    void DrawIndexed(uint32_t IndexCount, uint32_t FirstIndex) override;
    void End() override;

    bgfx::ViewId GetViewId() const { return ViewId; }

private:
    FBGFXDevice& Owner;
    bgfx::ViewId ViewId;
    IRHIRenderTarget* BoundTarget = nullptr;
    FRHIColor ClearColor;
    bool bClearRequested = false;
    bool bTouched = false;
    bgfx::ProgramHandle BoundProgram = BGFX_INVALID_HANDLE;
    FRHIPipelineState PipelineState;
    bgfx::VertexBufferHandle BoundVertexBuffer = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle BoundIndexBuffer = BGFX_INVALID_HANDLE;
    uint32_t BoundVertexCount = 0;
    uint32_t BoundIndexCount = 0;
    bool bLoggedUniformBinding = false;
    bool bLoggedDrawSubmission = false;
};

class FBGFXDevice final : public IRHIDevice
{
public:
    ~FBGFXDevice() override;

    bool Initialize(const FRHIDeviceDesc& InDesc) override;
    void Shutdown() override;
    bool IsInitialized() const override { return bInitialized; }
    const char* GetBackendName() const override { return "BGFX"; }
    ERHIGraphicsAPI GetGraphicsAPI() const override
    {
        if (!bInitialized)
            return Desc.GraphicsAPI;

        switch (bgfx::getRendererType())
        {
        case bgfx::RendererType::Vulkan: return ERHIGraphicsAPI::Vulkan;
        case bgfx::RendererType::Direct3D11: return ERHIGraphicsAPI::Direct3D11;
        case bgfx::RendererType::Direct3D12: return ERHIGraphicsAPI::Direct3D12;
        case bgfx::RendererType::Metal: return ERHIGraphicsAPI::Metal;
        case bgfx::RendererType::OpenGL: return ERHIGraphicsAPI::OpenGL;
        case bgfx::RendererType::OpenGLES: return ERHIGraphicsAPI::OpenGLES;
        default: return ERHIGraphicsAPI::Default;
        }
    }
    FRHIDeviceCapabilities GetCapabilities() const override
    {
        FRHIDeviceCapabilities Capabilities;
        if (!bInitialized)
            return Capabilities;

        const bgfx::Caps* BGFXCapabilities = bgfx::getCaps();
        if (!BGFXCapabilities)
            return Capabilities;

        Capabilities.bIsKnown = true;
        Capabilities.bComputeShaders =
            (BGFXCapabilities->supported & BGFX_CAPS_COMPUTE) != 0;
        Capabilities.bGraphicsQueue = true;
        Capabilities.bComputeQueue = Capabilities.bComputeShaders;
        Capabilities.MaxComputeBindings = BGFXCapabilities->limits.maxComputeBindings;
        Capabilities.MaxTextureDimension2D = MaxBGFXDimension;
        Capabilities.MaxColorAttachments = 1;
        Capabilities.MaxVertexAttributes = FRHIVertexLayout::MaxAttributes;
        Capabilities.SupportedSampleCounts = 1u << 1;
        return Capabilities;
    }

    FRHIShaderCompilerOptions GetShaderCompilerOptions() const override
    {
        FRHIShaderCompilerOptions Options;
        Options.MatrixLayout = ERHIShaderMatrixLayout::ColumnMajor;

        // BGFX shaderc's raw path accepts GLSL only for its OpenGL profile.
        // Its D3D, Vulkan and Metal profiles consume HLSL and translate it
        // into the renderer's native shader representation.
        switch (bgfx::getRendererType())
        {
        case bgfx::RendererType::OpenGL:
            Options.SourceLanguage = ERHIShaderSourceLanguage::GLSL;
            Options.Profile = "glsl_430";
            break;
        case bgfx::RendererType::Direct3D11:
            Options.SourceLanguage = ERHIShaderSourceLanguage::HLSL;
            Options.Profile = "sm_5_0";
            break;
        case bgfx::RendererType::Direct3D12:
            Options.SourceLanguage = ERHIShaderSourceLanguage::HLSL;
            Options.Profile = "sm_6_0";
            break;
        case bgfx::RendererType::Vulkan:
        case bgfx::RendererType::Metal:
            Options.SourceLanguage = ERHIShaderSourceLanguage::HLSL;
            Options.Profile = "sm_5_0";
            break;
        default:
            Options.Profile.Empty();
            break;
        }
        return Options;
    }

    TUniquePtr<IRHIRenderTarget> CreateRenderTarget(const FRHIRenderTargetDesc& Desc) override;
    TUniquePtr<IRHITexture> CreateTexture(const FRHITextureDesc& Desc) override;
    TUniquePtr<IRHIVertexBuffer> CreateVertexBuffer(const FRHIVertexBufferDesc& Desc, const void* InitialData) override;
    TUniquePtr<IRHIIndexBuffer> CreateIndexBuffer(const FRHIIndexBufferDesc& Desc, const void* InitialData) override;
    TUniquePtr<IRHIStorageBuffer> CreateStorageBuffer(const FRHIStorageBufferDesc& Desc, const void* InitialData) override;
    bool CompileShader(const FRHIShaderCompileDesc& Desc, TArray<uint8_t>& OutBinary) override;
    TUniquePtr<IRHIShaderProgram> CreateShaderProgram(const FRHIShaderProgramDesc& Desc) override;
    TUniquePtr<IRHIComputeShaderProgram> CreateComputeShaderProgram(const FRHIComputeShaderProgramDesc& Desc) override;
    TUniquePtr<IRHIComputePass> CreateComputePass(const char* DebugName) override;
    TUniquePtr<IRHIUniform> CreateUniform(const FRHIUniformDesc& Desc) override;
    TUniquePtr<IRHIPass> CreatePass(const char* DebugName) override;

    void BeginFrame() override;
    void EndFrame() override;
    void WaitIdle() override;

    void ReleaseRenderTarget(FBGFXRenderTarget& Target);
    void ReleasePass(FBGFXPass& Pass);
    void ReleaseComputePass(FBGFXComputePass& Pass);

    bgfx::ViewId AllocateViewId();
    void ReleaseViewId(bgfx::ViewId ViewId);

    bool IsMainSwapChainAvailable() const { return !bHasMainSwapChain; }

private:
    bool EnsureInitialized(const FRHIRenderTargetDesc& InitialTarget);

    FRHIDeviceDesc Desc;
    bool bInitialized = false;
    bool bHasMainSwapChain = false;
    bool bInitializedWithMainSwapChain = false;
    bool bInFrame = false;
    uint32_t FrameStatsFrameCounter = 0;
    uint8_t FrameStatsSampleCount = 0;
    uint16_t NextViewId = 0;
    TArray<uint16_t> FreeViewIds;
};

FBGFXRenderTarget::FBGFXRenderTarget(
    FBGFXDevice& InOwner,
    const FRHIRenderTargetDesc& InDesc,
    bool bInMainSwapChain)
    : Owner(InOwner)
    , Desc(InDesc)
    , bMainSwapChain(bInMainSwapChain)
{
}

FBGFXRenderTarget::~FBGFXRenderTarget()
{
    if (bMainSwapChain)
    {
        // A non-main window's swap chain is explicitly destroyed. The main swap chain
        // belongs to bgfx's device and is torn down by Shutdown().
    }
    else if (bgfx::isValid(FrameBuffer))
    {
        bgfx::destroy(FrameBuffer);
        FrameBuffer = BGFX_INVALID_HANDLE;
    }

    DestroyOffscreenResources();
    Owner.ReleaseRenderTarget(*this);
}

bool FBGFXRenderTarget::IsValid() const
{
    if (Desc.Kind == ERHIRenderTargetKind::Window)
    {
        return bMainSwapChain ? Desc.Window.IsValid() : bgfx::isValid(FrameBuffer);
    }

    return bgfx::isValid(FrameBuffer);
}

bool FBGFXRenderTarget::CreateOffscreenResources()
{
    DestroyOffscreenResources();

    if (Desc.Width == 0 || Desc.Height == 0)
    {
        return false;
    }

    uint64_t TextureFlags = BGFX_TEXTURE_RT
        | BGFX_SAMPLER_U_CLAMP
        | BGFX_SAMPLER_V_CLAMP;
    if (Desc.ColorFormat == ERHIFormat::RGBA8Srgb)
    {
        TextureFlags |= BGFX_TEXTURE_SRGB;
    }

    ColorTexture = bgfx::createTexture2D(
        static_cast<uint16_t>(std::min(Desc.Width, MaxBGFXDimension)),
        static_cast<uint16_t>(std::min(Desc.Height, MaxBGFXDimension)),
        false,
        1,
        ToBGFXFormat(Desc.ColorFormat, false),
        TextureFlags);

    DepthTexture = bgfx::createTexture2D(
        static_cast<uint16_t>(std::min(Desc.Width, MaxBGFXDimension)),
        static_cast<uint16_t>(std::min(Desc.Height, MaxBGFXDimension)),
        false,
        1,
        ToBGFXFormat(Desc.DepthFormat, true),
        BGFX_TEXTURE_RT);

    if (!bgfx::isValid(ColorTexture) || !bgfx::isValid(DepthTexture))
    {
        DestroyOffscreenResources();
        return false;
    }

    bgfx::Attachment Attachments[2];
    Attachments[0].init(ColorTexture);
    Attachments[1].init(DepthTexture);
    FrameBuffer = bgfx::createFrameBuffer(2, Attachments, true);

    if (!bgfx::isValid(FrameBuffer))
    {
        DestroyOffscreenResources();
        return false;
    }

    // createFrameBuffer(..., destroyTextures=true) now owns both textures.
    ColorTexture = BGFX_INVALID_HANDLE;
    DepthTexture = BGFX_INVALID_HANDLE;
    RefreshTextureViews();
    return true;
}

void FBGFXRenderTarget::RefreshTextureViews()
{
    ColorTextureView.Reset();
    DepthTextureView.Reset();

    if (!bgfx::isValid(FrameBuffer) || Desc.Kind != ERHIRenderTargetKind::Offscreen)
    {
        return;
    }

    const bgfx::TextureHandle ColorHandle = bgfx::getTexture(FrameBuffer, 0);
    const bgfx::TextureHandle DepthHandle = bgfx::getTexture(FrameBuffer, 1);

    FRHITextureDesc ColorDesc;
    ColorDesc.Width = Desc.Width;
    ColorDesc.Height = Desc.Height;
    ColorDesc.Format = Desc.ColorFormat;
    ColorDesc.Usage = ERHITextureUsage::RenderTarget;
    ColorDesc.DebugName = "RenderTargetColor";

    FRHITextureDesc DepthDesc;
    DepthDesc.Width = Desc.Width;
    DepthDesc.Height = Desc.Height;
    DepthDesc.Format = Desc.DepthFormat;
    DepthDesc.Usage = ERHITextureUsage::DepthStencil;
    DepthDesc.DebugName = "RenderTargetDepth";

    if (bgfx::isValid(ColorHandle))
    {
        ColorTextureView = TUniquePtr<FBGFXTexture>(
            new FBGFXTexture(ColorDesc, ColorHandle, false));
    }

    if (bgfx::isValid(DepthHandle))
    {
        DepthTextureView = TUniquePtr<FBGFXTexture>(
            new FBGFXTexture(DepthDesc, DepthHandle, false));
    }
}

void FBGFXRenderTarget::DestroyOffscreenResources()
{
    ColorTextureView.Reset();
    DepthTextureView.Reset();

    if (bgfx::isValid(FrameBuffer))
    {
        bgfx::destroy(FrameBuffer);
        FrameBuffer = BGFX_INVALID_HANDLE;
        ColorTexture = BGFX_INVALID_HANDLE;
        DepthTexture = BGFX_INVALID_HANDLE;
        return;
    }

    if (bgfx::isValid(ColorTexture))
    {
        bgfx::destroy(ColorTexture);
        ColorTexture = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(DepthTexture))
    {
        bgfx::destroy(DepthTexture);
        DepthTexture = BGFX_INVALID_HANDLE;
    }
}

bool FBGFXRenderTarget::Resize(uint32_t Width, uint32_t Height)
{
    if (Width == 0 || Height == 0)
    {
        return false;
    }

    if (Desc.Width == Width && Desc.Height == Height && IsValid())
    {
        return true;
    }

    Desc.Width = Width;
    Desc.Height = Height;

    if (Desc.Kind == ERHIRenderTargetKind::Window)
    {
        bgfx::SwapChain SwapChain;
        ConfigureSwapChain(SwapChain, Desc);

        if (bMainSwapChain)
        {
            bgfx::reset(Desc.bVSync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE, &SwapChain);
            return true;
        }

        if (bgfx::isValid(FrameBuffer))
        {
            bgfx::updateSwapChain(FrameBuffer, SwapChain);
            return true;
        }

        return false;
    }

    return CreateOffscreenResources();
}

FBGFXPass::FBGFXPass(FBGFXDevice& InOwner, bgfx::ViewId InViewId, const char* DebugName)
    : Owner(InOwner)
    , ViewId(InViewId)
{
    if (DebugName && DebugName[0] != '\0')
    {
        bgfx::setViewName(ViewId, DebugName);
    }
}

FBGFXPass::~FBGFXPass()
{
    Owner.ReleasePass(*this);
}

void FBGFXPass::Begin(IRHIRenderTarget& Target, const FRHIRect& Viewport)
{
    BoundTarget = &Target;

    auto* BGFXTarget = static_cast<FBGFXRenderTarget*>(&Target);
    bgfx::setViewFrameBuffer(ViewId, BGFXTarget->GetFrameBuffer());

    const uint32_t Width = Viewport.Width != 0 ? Viewport.Width : Target.GetWidth();
    const uint32_t Height = Viewport.Height != 0 ? Viewport.Height : Target.GetHeight();

    bgfx::setViewRect(
        ViewId,
        static_cast<int16_t>(Viewport.X),
        static_cast<int16_t>(Viewport.Y),
        static_cast<uint16_t>(std::min(Width, MaxBGFXDimension)),
        static_cast<uint16_t>(std::min(Height, MaxBGFXDimension)));

    bClearRequested = false;
    bTouched = false;
    BoundProgram = BGFX_INVALID_HANDLE;
    PipelineState = FRHIPipelineState();
    BoundVertexBuffer = BGFX_INVALID_HANDLE;
    BoundIndexBuffer = BGFX_INVALID_HANDLE;
    BoundVertexCount = 0;
    BoundIndexCount = 0;
}

void FBGFXPass::SetClearColor(const FRHIColor& InColor)
{
    ClearColor = InColor;
}

void FBGFXPass::Clear()
{
    bClearRequested = true;
    bgfx::setViewClear(
        ViewId,
        BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL,
        ToBGFXClearColor(ClearColor),
        1.0f,
        0);
    bgfx::touch(ViewId);
    bTouched = true;
}


void FBGFXPass::SetPipelineState(const FRHIPipelineState& State)
{
    PipelineState = State;
}

void FBGFXPass::BindProgram(IRHIShaderProgram& Program)
{
    auto* BGFXProgram = static_cast<FBGFXShaderProgram*>(&Program);
    BoundProgram = BGFXProgram && BGFXProgram->IsValid()
        ? BGFXProgram->GetHandle()
        : bgfx::ProgramHandle{ bgfx::kInvalidHandle };
}

void FBGFXPass::BindVertexBuffer(IRHIVertexBuffer& Buffer)
{
    auto* BGFXBuffer = static_cast<FBGFXVertexBuffer*>(&Buffer);
    if (!BGFXBuffer || !BGFXBuffer->IsValid())
    {
        BoundVertexBuffer = BGFX_INVALID_HANDLE;
        BoundVertexCount = 0;
        return;
    }
    BoundVertexBuffer = BGFXBuffer->GetHandle();
    BoundVertexCount = BGFXBuffer->GetDesc().Size / BGFXBuffer->GetDesc().Layout.Stride;
}

void FBGFXPass::BindIndexBuffer(IRHIIndexBuffer& Buffer)
{
    auto* BGFXBuffer = static_cast<FBGFXIndexBuffer*>(&Buffer);
    if (!BGFXBuffer || !BGFXBuffer->IsValid())
    {
        BoundIndexBuffer = BGFX_INVALID_HANDLE;
        BoundIndexCount = 0;
        return;
    }
    BoundIndexBuffer = BGFXBuffer->GetHandle();
    const uint32_t IndexStride = BGFXBuffer->GetDesc().b32BitIndices ? sizeof(uint32_t) : sizeof(uint16_t);
    BoundIndexCount = BGFXBuffer->GetDesc().Size / IndexStride;
}

namespace
{
    uint64_t ToBGFXPipelineFlags(const FRHIPipelineState& State)
    {
        uint64_t Flags = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;
        if (State.bDepthTest)
        {
            switch (State.DepthCompare)
            {
            case ERHIDepthCompare::Always: Flags |= BGFX_STATE_DEPTH_TEST_ALWAYS; break;
            case ERHIDepthCompare::Less: Flags |= BGFX_STATE_DEPTH_TEST_LESS; break;
            case ERHIDepthCompare::LessEqual: Flags |= BGFX_STATE_DEPTH_TEST_LEQUAL; break;
            case ERHIDepthCompare::Equal: Flags |= BGFX_STATE_DEPTH_TEST_EQUAL; break;
            case ERHIDepthCompare::GreaterEqual: Flags |= BGFX_STATE_DEPTH_TEST_GEQUAL; break;
            case ERHIDepthCompare::Greater: Flags |= BGFX_STATE_DEPTH_TEST_GREATER; break;
            case ERHIDepthCompare::NotEqual: Flags |= BGFX_STATE_DEPTH_TEST_NOTEQUAL; break;
            case ERHIDepthCompare::Never: Flags |= BGFX_STATE_DEPTH_TEST_NEVER; break;
            }
        }
        if (State.bDepthWrite) Flags |= BGFX_STATE_WRITE_Z;
        if (State.bBlendEnabled) Flags |= BGFX_STATE_BLEND_ALPHA;
        if (State.CullMode == ERHICullMode::Clockwise) Flags |= BGFX_STATE_CULL_CW;
        if (State.CullMode == ERHICullMode::CounterClockwise) Flags |= BGFX_STATE_CULL_CCW;
        return Flags;
    }
}


void FBGFXPass::BindTexture(uint8_t Stage, IRHIUniform& Sampler, IRHITexture& Texture)
{
    auto* BGFXSampler = static_cast<FBGFXUniform*>(&Sampler);
    auto* BGFXTexture = static_cast<FBGFXTexture*>(&Texture);
    if (BGFXSampler->IsValid() && BGFXTexture->IsValid()
        && BGFXSampler->GetDesc().Type == ERHIUniformType::Sampler)
    {
        bgfx::setTexture(Stage, BGFXSampler->GetHandle(), BGFXTexture->GetHandle());
    }
}

void FBGFXPass::SetUniform(IRHIUniform& Uniform, const void* Data, uint16_t Count)
{
    auto* BGFXUniform = static_cast<FBGFXUniform*>(&Uniform);
    if (!BGFXUniform->IsValid() || !Data || Count == 0
        || BGFXUniform->GetDesc().Type == ERHIUniformType::Sampler
        || Count > BGFXUniform->GetDesc().Count)
    {
        if (!bLoggedUniformBinding)
        {
            TELOS_LOG(LogCore, Warning,
                "[RHI/BGFX] Uniform update rejected: valid={}, data={}, count={}, capacity={}, name='{}'.",
                BGFXUniform->IsValid(), Data != nullptr, Count, BGFXUniform->GetDesc().Count,
                BGFXUniform->GetDesc().Name);
            bLoggedUniformBinding = true;
        }
        return;
    }

    if (!bLoggedUniformBinding)
    {
        TELOS_LOG(LogCore, Info,
            "[RHI/BGFX] First uniform update: name='{}', type={}, count={}.",
            BGFXUniform->GetDesc().Name,
            static_cast<uint32_t>(BGFXUniform->GetDesc().Type),
            Count);
        bLoggedUniformBinding = true;
    }

    if (BGFXUniform->GetDesc().Type == ERHIUniformType::Mat3
        || BGFXUniform->GetDesc().Type == ERHIUniformType::Mat4)
    {
        const uint32_t Dimension = BGFXUniform->GetDesc().Type == ERHIUniformType::Mat3 ? 3u : 4u;
        const uint32_t MatrixElementCount = Dimension * Dimension;
        const float* Source = static_cast<const float*>(Data);
        TArray<float> Transposed;
        Transposed.Reserve(static_cast<int32_t>(Count) * static_cast<int32_t>(MatrixElementCount));
        for (uint16_t MatrixIndex = 0; MatrixIndex < Count; ++MatrixIndex)
        {
            const float* Matrix = Source + static_cast<uint32_t>(MatrixIndex) * MatrixElementCount;
            for (uint32_t Column = 0; Column < Dimension; ++Column)
            {
                for (uint32_t Row = 0; Row < Dimension; ++Row)
                    Transposed.Add(Matrix[Row * Dimension + Column]);
            }
        }
        // bgfx shader uniforms use the native column-major matrix representation.
        bgfx::setUniform(BGFXUniform->GetHandle(), Transposed.GetData(), Count);
        return;
    }

    bgfx::setUniform(BGFXUniform->GetHandle(), Data, Count);
}

void FBGFXPass::Draw(uint32_t VertexCount, uint32_t FirstVertex)
{
    const bool bCanSubmit = bgfx::isValid(BoundVertexBuffer)
        && bgfx::isValid(BoundProgram) && VertexCount > 0
        && static_cast<uint64_t>(FirstVertex) + VertexCount <= BoundVertexCount;
    if (!bCanSubmit)
    {
        if (!bLoggedDrawSubmission)
        {
            TELOS_LOG(LogCore, Warning,
                "[RHI/BGFX] Draw rejected: vertexBuffer={}, program={}, requestedVertices={}, firstVertex={}, availableVertices={}, view={}.",
                bgfx::isValid(BoundVertexBuffer), bgfx::isValid(BoundProgram),
                VertexCount, FirstVertex, BoundVertexCount, ViewId);
            bLoggedDrawSubmission = true;
        }
        return;
    }

    bgfx::setVertexBuffer(0, BoundVertexBuffer, FirstVertex, VertexCount);
    bgfx::setState(ToBGFXPipelineFlags(PipelineState));
    bgfx::submit(ViewId, BoundProgram);
    bTouched = true;

    if (!bLoggedDrawSubmission)
    {
        TELOS_LOG(LogCore, Info,
            "[RHI/BGFX] Draw submitted: vertices={}, firstVertex={}, view={}.",
            VertexCount, FirstVertex, ViewId);
        bLoggedDrawSubmission = true;
    }
}

void FBGFXPass::DrawIndexed(uint32_t IndexCount, uint32_t FirstIndex)
{
    if (bgfx::isValid(BoundVertexBuffer) && bgfx::isValid(BoundIndexBuffer)
        && bgfx::isValid(BoundProgram) && IndexCount > 0
        && static_cast<uint64_t>(FirstIndex) + IndexCount <= BoundIndexCount)
    {
        bgfx::setVertexBuffer(0, BoundVertexBuffer);
        bgfx::setIndexBuffer(BoundIndexBuffer, FirstIndex, IndexCount);
        bgfx::setState(ToBGFXPipelineFlags(PipelineState));
        bgfx::submit(ViewId, BoundProgram);
        bTouched = true;
    }
}

void FBGFXPass::End()
{
    if (!bTouched)
    {
        bgfx::touch(ViewId);
        bTouched = true;
    }

    BoundTarget = nullptr;
    bClearRequested = false;
}

TUniquePtr<IRHIDevice> CreateBGFXDevice()
{
    return TUniquePtr<IRHIDevice>(new FBGFXDevice());
}

FBGFXDevice::~FBGFXDevice()
{
    Shutdown();
}

bool FBGFXDevice::Initialize(const FRHIDeviceDesc& InDesc)
{
    Desc = InDesc;
    return true;
}

bool FBGFXDevice::EnsureInitialized(const FRHIRenderTargetDesc& InitialTarget)
{
    if (bInitialized)
    {
        return true;
    }

    if (InitialTarget.Kind == ERHIRenderTargetKind::Window && !InitialTarget.Window.IsValid())
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Cannot initialize without a valid native window handle.");
        return false;
    }

    bgfx::RendererType::Enum Renderer = bgfx::RendererType::Count;
    if (!ResolveBGFXRenderer(Desc.GraphicsAPI, Renderer))
        return false;

    TELOS_LOG(LogCore, Info, "[RHI/BGFX] Selected renderer: {} ({}).",
        bgfx::getRendererName(Renderer), static_cast<uint32_t>(Renderer));

    bgfx::Init Init;
    Init.type = Renderer;
    Init.fallback = false;
    Init.debug = Desc.bEnableDebug;
    Init.platformData.type = ToBGFXWindowHandleType(InitialTarget.Window.Kind);
    Init.reset = Desc.bVSync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;

    if (InitialTarget.Kind == ERHIRenderTargetKind::Window)
    {
        TELOS_LOG(LogCore, Info,
            "[RHI/BGFX] Initial window: kind={}, native-window=0x{:x}, native-display=0x{:x}, size={}x{}.",
            static_cast<uint32_t>(InitialTarget.Window.Kind),
            static_cast<uintptr_t>(InitialTarget.Window.Window),
            static_cast<uintptr_t>(InitialTarget.Window.Display),
            InitialTarget.Width,
            InitialTarget.Height);
        // BGFX keeps the native window/display pair on the initial swap-chain
        // description; PlatformData only carries the native handle type/context.
        ConfigureSwapChain(Init.swapChain, InitialTarget);
    }

    if (!bgfx::init(Init))
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] bgfx::init failed.");
        return false;
    }

    bInitialized = true;
    bInitializedWithMainSwapChain = InitialTarget.Kind == ERHIRenderTargetKind::Window;
    TELOS_LOG(
        LogCore,
        Info,
        "[RHI/BGFX] Device initialized with renderer '{}'.",
        bgfx::getRendererName(bgfx::getCaps()->rendererType));
    return true;
}

void FBGFXDevice::Shutdown()
{
    if (!bInitialized)
    {
        return;
    }

    bgfx::shutdown();
    bInitialized = false;
    bHasMainSwapChain = false;
    bInitializedWithMainSwapChain = false;
    bInFrame = false;
    FrameStatsFrameCounter = 0;
    FrameStatsSampleCount = 0;
    NextViewId = 0;
    FreeViewIds.Empty();
}

TUniquePtr<IRHIRenderTarget> FBGFXDevice::CreateRenderTarget(const FRHIRenderTargetDesc& InDesc)
{
    if (InDesc.Width == 0 || InDesc.Height == 0)
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Refusing to create a zero-sized render target.");
        return TUniquePtr<IRHIRenderTarget>();
    }

    if (!EnsureInitialized(InDesc))
    {
        return TUniquePtr<IRHIRenderTarget>();
    }

    if (InDesc.Kind == ERHIRenderTargetKind::Window)
    {
        if (!bHasMainSwapChain)
        {
            if (!bInitializedWithMainSwapChain)
            {
                TELOS_LOG(LogCore, Error,
                    "[RHI/BGFX] The device was initialized without a window and cannot "
                    "acquire a main swap chain afterwards.");
                return TUniquePtr<IRHIRenderTarget>();
            }

            bHasMainSwapChain = true;
            return TUniquePtr<IRHIRenderTarget>(new FBGFXRenderTarget(*this, InDesc, true));
        }

        if (!(bgfx::getCaps()->supported & BGFX_CAPS_SWAP_CHAIN))
        {
            TELOS_LOG(LogCore, Error,
                "[RHI/BGFX] This renderer does not support multiple window swap chains.");
            return TUniquePtr<IRHIRenderTarget>();
        }

        bgfx::SwapChain SwapChain;
        ConfigureSwapChain(SwapChain, InDesc);
        const bgfx::FrameBufferHandle FrameBuffer = bgfx::createFrameBuffer(SwapChain);

        if (!bgfx::isValid(FrameBuffer))
        {
            TELOS_LOG(LogCore, Error, "[RHI/BGFX] Failed to create a window swap chain.");
            return TUniquePtr<IRHIRenderTarget>();
        }

        auto* Target = new FBGFXRenderTarget(*this, InDesc, false);
        Target->FrameBuffer = FrameBuffer;
        return TUniquePtr<IRHIRenderTarget>(Target);
    }

    auto* Target = new FBGFXRenderTarget(*this, InDesc, false);
    if (!Target->CreateOffscreenResources())
    {
        delete Target;
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Failed to create an offscreen render target.");
        return TUniquePtr<IRHIRenderTarget>();
    }

    return TUniquePtr<IRHIRenderTarget>(Target);
}

TUniquePtr<IRHITexture> FBGFXDevice::CreateTexture(const FRHITextureDesc& InDesc)
{
    uint32_t FullMipCount = 1;
    for (uint32_t MipWidth = InDesc.Width, MipHeight = InDesc.Height;
        MipWidth > 1 || MipHeight > 1; ++FullMipCount)
    {
        MipWidth = std::max(1u, MipWidth / 2);
        MipHeight = std::max(1u, MipHeight / 2);
    }

    if (!bInitialized || !InDesc.IsValid()
        || InDesc.Dimension != ERHITextureDimension::Texture2D
        || InDesc.Depth != 1 || InDesc.ArrayLayers != 1 || InDesc.SampleCount != 1
        || InDesc.Width > MaxBGFXDimension || InDesc.Height > MaxBGFXDimension
        || (InDesc.NumMips != 1 && InDesc.NumMips != FullMipCount))
    {
        TELOS_LOG(LogCore, Error,
            "[RHI/BGFX] Cannot create texture '{}': invalid device state or description.",
            InDesc.DebugName ? InDesc.DebugName : "Unnamed");
        return TUniquePtr<IRHITexture>();
    }

    const bgfx::TextureFormat::Enum Format = ToBGFXFormat(
        InDesc.Format,
        InDesc.Usage == ERHITextureUsage::DepthStencil);
    const uint64_t Flags = ToBGFXTextureFlags(InDesc);
    const bgfx::TextureHandle Handle = bgfx::createTexture2D(
        static_cast<uint16_t>(InDesc.Width),
        static_cast<uint16_t>(InDesc.Height),
        InDesc.NumMips > 1,
        1,
        Format,
        Flags);

    if (!bgfx::isValid(Handle))
    {
        TELOS_LOG(LogCore, Error,
            "[RHI/BGFX] Failed to create texture '{}'.",
            InDesc.DebugName ? InDesc.DebugName : "Unnamed");
        return TUniquePtr<IRHITexture>();
    }

    return TUniquePtr<IRHITexture>(new FBGFXTexture(InDesc, Handle, true));
}


TUniquePtr<IRHIVertexBuffer> FBGFXDevice::CreateVertexBuffer(
    const FRHIVertexBufferDesc& InDesc,
    const void* InitialData)
{
    if (!bInitialized || !InitialData || InDesc.Size == 0 || InDesc.Usage != ERHIBufferUsage::Static
        || !InDesc.Layout.IsValid() || InDesc.Layout.Stride > 255
        || InDesc.Size % InDesc.Layout.Stride != 0)
        return TUniquePtr<IRHIVertexBuffer>();

    bgfx::VertexLayout Layout;
    Layout.begin();
    uint16_t CurrentOffset = 0;
    for (uint8_t Index = 0; Index < InDesc.Layout.AttributeCount; ++Index)
    {
        const FRHIVertexAttribute& Attribute = InDesc.Layout.Attributes[Index];
        if (Attribute.Offset < CurrentOffset || Attribute.Offset > InDesc.Layout.Stride)
            return TUniquePtr<IRHIVertexBuffer>();
        if (Attribute.Offset > CurrentOffset)
            Layout.skip(static_cast<uint8_t>(Attribute.Offset - CurrentOffset));

        bgfx::Attrib::Enum Semantic = bgfx::Attrib::Position;
        switch (Attribute.Element)
        {
        case ERHIVertexElement::Position: Semantic = bgfx::Attrib::Position; break;
        case ERHIVertexElement::Normal: Semantic = bgfx::Attrib::Normal; break;
        case ERHIVertexElement::Tangent: Semantic = bgfx::Attrib::Tangent; break;
        case ERHIVertexElement::Bitangent: Semantic = bgfx::Attrib::Bitangent; break;
        case ERHIVertexElement::TexCoord0: Semantic = bgfx::Attrib::TexCoord0; break;
        case ERHIVertexElement::TexCoord1: Semantic = bgfx::Attrib::TexCoord1; break;
        case ERHIVertexElement::Color0: Semantic = bgfx::Attrib::Color0; break;
        case ERHIVertexElement::BlendIndices: Semantic = bgfx::Attrib::Indices; break;
        case ERHIVertexElement::BlendWeights: Semantic = bgfx::Attrib::Weight; break;
        }

        uint8_t Components = 3;
        uint8_t ComponentBytes = 4;
        bgfx::AttribType::Enum Type = bgfx::AttribType::Float;
        bool bNormalized = false;
        switch (Attribute.Format)
        {
        case ERHIVertexFormat::Float1: Components = 1; break;
        case ERHIVertexFormat::Float2: Components = 2; break;
        case ERHIVertexFormat::Float3: Components = 3; break;
        case ERHIVertexFormat::Float4: Components = 4; break;
        case ERHIVertexFormat::UInt8x4: Components = 4; ComponentBytes = 1; Type = bgfx::AttribType::Uint8; break;
        case ERHIVertexFormat::UNorm8x4: Components = 4; ComponentBytes = 1; Type = bgfx::AttribType::Uint8; bNormalized = true; break;
        case ERHIVertexFormat::Int16x2: Components = 2; ComponentBytes = 2; Type = bgfx::AttribType::Int16; break;
        case ERHIVertexFormat::Int16x4: Components = 4; ComponentBytes = 2; Type = bgfx::AttribType::Int16; break;
        case ERHIVertexFormat::SNorm16x2: Components = 2; ComponentBytes = 2; Type = bgfx::AttribType::Int16; bNormalized = true; break;
        case ERHIVertexFormat::SNorm16x4: Components = 4; ComponentBytes = 2; Type = bgfx::AttribType::Int16; bNormalized = true; break;
        }
        Layout.add(Semantic, Components, Type, bNormalized);
        CurrentOffset = static_cast<uint16_t>(Attribute.Offset + Components * ComponentBytes);
    }
    if (CurrentOffset > InDesc.Layout.Stride)
        return TUniquePtr<IRHIVertexBuffer>();
    if (CurrentOffset < InDesc.Layout.Stride)
        Layout.skip(static_cast<uint8_t>(InDesc.Layout.Stride - CurrentOffset));
    Layout.end();
    if (Layout.getStride() != InDesc.Layout.Stride)
        return TUniquePtr<IRHIVertexBuffer>();

    const bgfx::Memory* Memory = bgfx::copy(InitialData, InDesc.Size);
    const bgfx::VertexBufferHandle Handle = bgfx::createVertexBuffer(Memory, Layout);
    if (!bgfx::isValid(Handle))
        return TUniquePtr<IRHIVertexBuffer>();

    return TUniquePtr<IRHIVertexBuffer>(new FBGFXVertexBuffer(InDesc, Handle));
}

TUniquePtr<IRHIIndexBuffer> FBGFXDevice::CreateIndexBuffer(
    const FRHIIndexBufferDesc& InDesc,
    const void* InitialData)
{
    if (!bInitialized || !InitialData || InDesc.Size == 0 || InDesc.Usage != ERHIBufferUsage::Static
        || InDesc.Size % (InDesc.b32BitIndices ? sizeof(uint32_t) : sizeof(uint16_t)) != 0)
        return TUniquePtr<IRHIIndexBuffer>();

    const uint16_t Flags = InDesc.b32BitIndices ? BGFX_BUFFER_INDEX32 : BGFX_BUFFER_NONE;
    const bgfx::IndexBufferHandle Handle = bgfx::createIndexBuffer(
        bgfx::copy(InitialData, InDesc.Size), Flags);
    if (!bgfx::isValid(Handle))
        return TUniquePtr<IRHIIndexBuffer>();

    return TUniquePtr<IRHIIndexBuffer>(new FBGFXIndexBuffer(InDesc, Handle));
}

TUniquePtr<IRHIStorageBuffer> FBGFXDevice::CreateStorageBuffer(
    const FRHIStorageBufferDesc& InDesc,
    const void* InitialData)
{
    if (!bInitialized || !InDesc.IsValid())
        return TUniquePtr<IRHIStorageBuffer>();

    // This BGFX revision exposes compute buffers through vertex/index buffer
    // handles. A four-byte scalar vertex layout gives the RHI a byte-addressable
    // backing allocation without leaking BGFX types into public interfaces.
    bgfx::VertexLayout Layout;
    Layout.begin();
    Layout.add(bgfx::Attrib::Position, 1, bgfx::AttribType::Float);
    Layout.end();

    uint16_t Flags = 0;
    switch (InDesc.Access)
    {
    case ERHIAccess::Read:
        Flags = BGFX_BUFFER_COMPUTE_READ;
        break;
    case ERHIAccess::Write:
        Flags = BGFX_BUFFER_COMPUTE_WRITE;
        break;
    case ERHIAccess::ReadWrite:
        Flags = BGFX_BUFFER_COMPUTE_READ_WRITE;
        break;
    default:
        return TUniquePtr<IRHIStorageBuffer>();
    }

    const uint32_t ElementCount = InDesc.Size / sizeof(uint32_t);
    const bool bNeedsComputeWrite =
        InDesc.Access == ERHIAccess::Write || InDesc.Access == ERHIAccess::ReadWrite;
    if (bNeedsComputeWrite && InitialData)
    {
        // BGFX forbids CPU-initializing a buffer that compute shaders may write.
        // Create the allocation zeroed; CPU-side updates are intentionally
        // rejected for writable buffers instead of tripping a backend assert.
        TELOS_LOG(LogCore, Warning,
            "[RHI/BGFX] Ignoring CPU initial data for writable storage buffer '{}'.",
            InDesc.DebugName ? InDesc.DebugName : "Unnamed");
        InitialData = nullptr;
    }

    const bgfx::DynamicVertexBufferHandle Handle = InitialData
        ? bgfx::createDynamicVertexBuffer(bgfx::copy(InitialData, InDesc.Size), Layout, Flags)
        : bgfx::createDynamicVertexBuffer(ElementCount, Layout, Flags);
    if (!bgfx::isValid(Handle))
        return TUniquePtr<IRHIStorageBuffer>();

    return TUniquePtr<IRHIStorageBuffer>(new FBGFXStorageBuffer(InDesc, Handle));
}

bool FBGFXDevice::CompileShader(
    const FRHIShaderCompileDesc& Desc,
    TArray<uint8_t>& OutBinary)
{
    if (!bInitialized)
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Cannot compile a shader before device initialization.");
        return false;
    }
    return CompileBGFXShader(Desc, bgfx::getRendererType(), OutBinary);
}

TUniquePtr<IRHIShaderProgram> FBGFXDevice::CreateShaderProgram(
    const FRHIShaderProgramDesc& InDesc)
{
    if (!bInitialized || !InDesc.IsValid())
        return TUniquePtr<IRHIShaderProgram>();

    const bgfx::ShaderHandle VertexShader = bgfx::createShader(
        bgfx::copy(InDesc.VertexShaderData, InDesc.VertexShaderSize));
    if (!bgfx::isValid(VertexShader))
        return TUniquePtr<IRHIShaderProgram>();

    const bgfx::ShaderHandle FragmentShader = bgfx::createShader(
        bgfx::copy(InDesc.FragmentShaderData, InDesc.FragmentShaderSize));
    if (!bgfx::isValid(FragmentShader))
    {
        bgfx::destroy(VertexShader);
        return TUniquePtr<IRHIShaderProgram>();
    }

    const bgfx::ProgramHandle Program = bgfx::createProgram(VertexShader, FragmentShader, true);
    if (!bgfx::isValid(Program))
    {
        bgfx::destroy(VertexShader);
        bgfx::destroy(FragmentShader);
        return TUniquePtr<IRHIShaderProgram>();
    }

    return TUniquePtr<IRHIShaderProgram>(new FBGFXShaderProgram(Program));
}


TUniquePtr<IRHIComputeShaderProgram> FBGFXDevice::CreateComputeShaderProgram(
    const FRHIComputeShaderProgramDesc& InDesc)
{
    if (!bInitialized || !InDesc.IsValid())
        return TUniquePtr<IRHIComputeShaderProgram>();

    const FRHIDeviceCapabilities Capabilities = GetCapabilities();
    if (!Capabilities.bIsKnown || !Capabilities.bComputeShaders)
    {
        TELOS_LOG(LogCore, Warning,
            "[RHI/BGFX] Cannot create a compute program: compute shaders are not supported by the active renderer.");
        return TUniquePtr<IRHIComputeShaderProgram>();
    }

    const bgfx::ShaderHandle ComputeShader = bgfx::createShader(
        bgfx::copy(InDesc.ComputeShaderData, InDesc.ComputeShaderSize));
    if (!bgfx::isValid(ComputeShader))
        return TUniquePtr<IRHIComputeShaderProgram>();

    // BGFX uses the single-shader createProgram overload for compute programs.
    // Passing true transfers shader lifetime to the returned program.
    const bgfx::ProgramHandle Program = bgfx::createProgram(ComputeShader, true);
    if (!bgfx::isValid(Program))
    {
        bgfx::destroy(ComputeShader);
        return TUniquePtr<IRHIComputeShaderProgram>();
    }

    return TUniquePtr<IRHIComputeShaderProgram>(new FBGFXComputeShaderProgram(Program));
}

FBGFXComputePass::FBGFXComputePass(
    FBGFXDevice& InOwner,
    bgfx::ViewId InViewId,
    const char* DebugName)
    : Owner(InOwner)
    , ViewId(InViewId)
{
    if (DebugName && DebugName[0] != '\0')
        bgfx::setViewName(ViewId, DebugName);
}

FBGFXComputePass::~FBGFXComputePass()
{
    Owner.ReleaseComputePass(*this);
}

bool FBGFXComputePass::Begin()
{
    if (!Owner.IsInitialized() || !Owner.GetCapabilities().bComputeShaders)
        return false;

    BoundProgram = BGFX_INVALID_HANDLE;
    StorageBindings.Empty();
    TextureBindings.Empty();
    bActive = true;
    return true;
}

bool FBGFXComputePass::BindStorageTexture(
    uint8_t Binding,
    IRHITexture& Texture,
    ERHIAccess Access)
{
    if (!bActive)
        return false;

    auto* BGFXTexture = static_cast<FBGFXTexture*>(&Texture);
    if (!BGFXTexture || !BGFXTexture->IsValid())
        return false;

    const FRHIDeviceCapabilities Capabilities = Owner.GetCapabilities();
    if (!Capabilities.bIsKnown || !Capabilities.bComputeShaders
        || Binding >= Capabilities.MaxComputeBindings)
        return false;

    for (FTextureBinding& Existing : TextureBindings)
    {
        if (Existing.Stage == Binding)
        {
            Existing.Handle = BGFXTexture->GetHandle();
            Existing.Access = Access;
            return true;
        }
    }

    FTextureBinding NewBinding;
    NewBinding.Stage = Binding;
    NewBinding.Handle = BGFXTexture->GetHandle();
    NewBinding.Access = Access;
    TextureBindings.Add(NewBinding);
    return true;
}

bool FBGFXComputePass::SetUniform(IRHIUniform& Uniform, const void* Data, uint16_t Count)
{
    if (!bActive)
        return false;

    auto* BGFXUniform = static_cast<FBGFXUniform*>(&Uniform);
    if (!BGFXUniform || !BGFXUniform->IsValid() || !Data || Count == 0
        || BGFXUniform->GetDesc().Type == ERHIUniformType::Sampler
        || Count > BGFXUniform->GetDesc().Count)
    {
        return false;
    }

    if (BGFXUniform->GetDesc().Type == ERHIUniformType::Mat3
        || BGFXUniform->GetDesc().Type == ERHIUniformType::Mat4)
    {
        const uint32_t Dimension = BGFXUniform->GetDesc().Type == ERHIUniformType::Mat3 ? 3u : 4u;
        const uint32_t MatrixElementCount = Dimension * Dimension;
        const float* Source = static_cast<const float*>(Data);
        TArray<float> Transposed;
        Transposed.Reserve(static_cast<int32_t>(Count) * static_cast<int32_t>(MatrixElementCount));
        for (uint16_t MatrixIndex = 0; MatrixIndex < Count; ++MatrixIndex)
        {
            const float* Matrix = Source + static_cast<uint32_t>(MatrixIndex) * MatrixElementCount;
            for (uint32_t Column = 0; Column < Dimension; ++Column)
            {
                for (uint32_t Row = 0; Row < Dimension; ++Row)
                    Transposed.Add(Matrix[Row * Dimension + Column]);
            }
        }
        bgfx::setUniform(BGFXUniform->GetHandle(), Transposed.GetData(), Count);
        return true;
    }

    bgfx::setUniform(BGFXUniform->GetHandle(), Data, Count);
    return true;
}

bool FBGFXComputePass::BindTexture(uint8_t Stage, IRHIUniform& Sampler, IRHITexture& Texture)
{
    if (!bActive)
        return false;

    auto* BGFXSampler = static_cast<FBGFXUniform*>(&Sampler);
    auto* BGFXTexture = static_cast<FBGFXTexture*>(&Texture);
    if (!BGFXSampler || !BGFXSampler->IsValid() || !BGFXTexture || !BGFXTexture->IsValid()
        || BGFXSampler->GetDesc().Type != ERHIUniformType::Sampler)
    {
        return false;
    }

    bgfx::setTexture(Stage, BGFXSampler->GetHandle(), BGFXTexture->GetHandle());
    return true;
}

bool FBGFXComputePass::BindProgram(IRHIComputeShaderProgram& Program)
{
    if (!bActive)
        return false;

    auto* BGFXProgram = static_cast<FBGFXComputeShaderProgram*>(&Program);
    if (!BGFXProgram || !BGFXProgram->IsValid())
    {
        BoundProgram = BGFX_INVALID_HANDLE;
        return false;
    }

    // Program handles are intentionally exposed only to this backend pass.
    // The wrapper owns the handle and remains the caller's lifetime responsibility.
    // FBGFXComputeShaderProgram provides the private handle accessor below.
    BoundProgram = BGFXProgram->GetHandle();
    return true;
}

bool FBGFXComputePass::BindStorageBuffer(
    uint8_t Binding,
    IRHIStorageBuffer& Buffer,
    ERHIAccess Access)
{
    if (!bActive)
        return false;

    auto* BGFXBuffer = static_cast<FBGFXStorageBuffer*>(&Buffer);
    if (!BGFXBuffer || !BGFXBuffer->IsValid())
        return false;

    const ERHIAccess AllocatedAccess = BGFXBuffer->GetDesc().Access;
    const bool bAccessAllowed = AllocatedAccess == ERHIAccess::ReadWrite
        || AllocatedAccess == Access;
    if (!bAccessAllowed)
        return false;

    const FRHIDeviceCapabilities Capabilities = Owner.GetCapabilities();
    if (!Capabilities.bIsKnown || !Capabilities.bComputeShaders
        || Binding >= Capabilities.MaxComputeBindings)
        return false;

    for (uint32_t Index = 0; Index < StorageBindings.Num(); ++Index)
    {
        if (StorageBindings[Index].Stage == Binding)
        {
            StorageBindings[Index].Handle = BGFXBuffer->GetHandle();
            StorageBindings[Index].Access = Access;
            return true;
        }
    }

    FStorageBinding NewBinding;
    NewBinding.Stage = Binding;
    NewBinding.Handle = BGFXBuffer->GetHandle();
    NewBinding.Access = Access;
    StorageBindings.Add(NewBinding);
    return true;
}

bool FBGFXComputePass::Dispatch(
    uint32_t GroupCountX,
    uint32_t GroupCountY,
    uint32_t GroupCountZ)
{
    if (!bActive || !bgfx::isValid(BoundProgram)
        || GroupCountX == 0 || GroupCountY == 0 || GroupCountZ == 0)
        return false;

    auto ToBGFXAccess = [](ERHIAccess Access, bgfx::Access::Enum& OutAccess)
    {
        switch (Access)
        {
        case ERHIAccess::Read: OutAccess = bgfx::Access::Read; return true;
        case ERHIAccess::Write: OutAccess = bgfx::Access::Write; return true;
        case ERHIAccess::ReadWrite: OutAccess = bgfx::Access::ReadWrite; return true;
        default: return false;
        }
    };

    for (uint32_t Index = 0; Index < StorageBindings.Num(); ++Index)
    {
        const FStorageBinding& Binding = StorageBindings[Index];
        if (!bgfx::isValid(Binding.Handle))
            return false;

        bgfx::Access::Enum BGFXAccess = bgfx::Access::Read;
        if (!ToBGFXAccess(Binding.Access, BGFXAccess))
            return false;
        bgfx::setBuffer(Binding.Stage, Binding.Handle, BGFXAccess);
    }

    for (uint32_t Index = 0; Index < TextureBindings.Num(); ++Index)
    {
        const FTextureBinding& Binding = TextureBindings[Index];
        if (!bgfx::isValid(Binding.Handle))
            return false;

        bgfx::Access::Enum BGFXAccess = bgfx::Access::Read;
        if (!ToBGFXAccess(Binding.Access, BGFXAccess))
            return false;
        bgfx::setImage(Binding.Stage, Binding.Handle, 0, BGFXAccess);
    }

    bgfx::dispatch(ViewId, BoundProgram, GroupCountX, GroupCountY, GroupCountZ);
    return true;
}

void FBGFXComputePass::End()
{
    bActive = false;
    BoundProgram = BGFX_INVALID_HANDLE;
    StorageBindings.Empty();
    TextureBindings.Empty();
}

TUniquePtr<IRHIUniform> FBGFXDevice::CreateUniform(const FRHIUniformDesc& InDesc)
{
    if (!bInitialized || !InDesc.IsValid())
        return TUniquePtr<IRHIUniform>();

    bgfx::UniformType::Enum Type = bgfx::UniformType::Sampler;
    switch (InDesc.Type)
    {
    case ERHIUniformType::Sampler: Type = bgfx::UniformType::Sampler; break;
    case ERHIUniformType::Vec4: Type = bgfx::UniformType::Vec4; break;
    case ERHIUniformType::Mat3: Type = bgfx::UniformType::Mat3; break;
    case ERHIUniformType::Mat4: Type = bgfx::UniformType::Mat4; break;
    }

    const bgfx::UniformHandle Handle = bgfx::createUniform(InDesc.Name, Type, InDesc.Count);
    if (!bgfx::isValid(Handle))
        return TUniquePtr<IRHIUniform>();

    return TUniquePtr<IRHIUniform>(new FBGFXUniform(InDesc, Handle));
}

TUniquePtr<IRHIPass> FBGFXDevice::CreatePass(const char* DebugName)
{
    if (!bInitialized)
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] Cannot create a pass before device initialization.");
        return TUniquePtr<IRHIPass>();
    }

    const bgfx::ViewId ViewId = AllocateViewId();
    if (ViewId == bgfx::kInvalidHandle)
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] No render-pass view ids remain.");
        return TUniquePtr<IRHIPass>();
    }

    return TUniquePtr<IRHIPass>(new FBGFXPass(*this, ViewId, DebugName));
}

TUniquePtr<IRHIComputePass> FBGFXDevice::CreateComputePass(const char* DebugName)
{
    if (!bInitialized || !GetCapabilities().bComputeShaders)
        return TUniquePtr<IRHIComputePass>();

    const bgfx::ViewId ViewId = AllocateViewId();
    if (ViewId == bgfx::kInvalidHandle)
    {
        TELOS_LOG(LogCore, Error, "[RHI/BGFX] No compute-pass view ids remain.");
        return TUniquePtr<IRHIComputePass>();
    }

    return TUniquePtr<IRHIComputePass>(new FBGFXComputePass(*this, ViewId, DebugName));
}

void FBGFXDevice::BeginFrame()
{
    bInFrame = true;
}

void FBGFXDevice::EndFrame()
{
    if (!bInitialized)
    {
        return;
    }

    bgfx::frame();

    // BGFX reports completed-frame statistics. Sample several frames so the
    // initial clear-only frame cannot be mistaken for the steady-state result.
    ++FrameStatsFrameCounter;
    if (FrameStatsSampleCount < 5 && FrameStatsFrameCounter % 60 == 0)
    {
        const bgfx::Stats* Stats = bgfx::getStats();
        if (Stats)
        {
            ++FrameStatsSampleCount;
            TELOS_LOG(LogCore, Info,
                "[RHI/BGFX] Frame stats sample {} (frame {}): draws={}, triangle-primitives={}, programs={}, vertex-buffers={}, backbuffer={}x{}.",
                static_cast<uint32_t>(FrameStatsSampleCount),
                FrameStatsFrameCounter,
                Stats->numDraw,
                Stats->numPrims[bgfx::Topology::TriList],
                Stats->numPrograms,
                Stats->numVertexBuffers,
                Stats->width,
                Stats->height);
        }
    }

    bInFrame = false;
}

void FBGFXDevice::WaitIdle()
{
    if (!bInitialized)
    {
        return;
    }

    bgfx::frame();
}

void FBGFXDevice::ReleaseRenderTarget(FBGFXRenderTarget& Target)
{
    if (Target.IsMainSwapChain())
    {
        bHasMainSwapChain = false;
    }
}

void FBGFXDevice::ReleasePass(FBGFXPass& Pass)
{
    ReleaseViewId(Pass.GetViewId());
}

void FBGFXDevice::ReleaseComputePass(FBGFXComputePass& Pass)
{
    ReleaseViewId(Pass.GetViewId());
}

bgfx::ViewId FBGFXDevice::AllocateViewId()
{
    if (!FreeViewIds.IsEmpty())
    {
        const uint16_t ViewId = FreeViewIds[FreeViewIds.Num() - 1];
        FreeViewIds.RemoveAt(FreeViewIds.Num() - 1);
        return ViewId;
    }

    if (NextViewId >= MaxBGFXViewCount)
    {
        return bgfx::kInvalidHandle;
    }

    return NextViewId++;
}

void FBGFXDevice::ReleaseViewId(bgfx::ViewId ViewId)
{
    if (ViewId < MaxBGFXViewCount)
    {
        FreeViewIds.Add(ViewId);
    }
}
