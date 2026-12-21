#include "RenderTest/RenderTestEngine.h"

#include "Core.h"
#include "Engine/Engine.h"
#include "GameFramework/World.h"
#include "GameFramework/WorldObject.h"
#include "GameFramework/Components/PrimitiveComponent.h"
#include "RenderCore/ShaderProgramFactory.h"
#include "RHI/RHIDevice.h"
#include "RHI/Primitives.h"
#include "Logging/Log.h"
#include "Math/Math.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace
{
    struct FRenderTestVertex
    {
        float Position[3];
        float UV[2];
    };

    constexpr std::array<FRenderTestVertex, 3> MakeTestTriangleVertices()
    {
        // The triangle is authored in local XY with its apex along +X and its
        // base spanning local Y. Positive 90-degree pitch maps its apex to +Z.
        return {{
            {{-0.75f, -0.75f, 0.0f}, {0.0f, 0.0f}},
            {{-0.75f,  0.75f, 0.0f}, {1.0f, 0.0f}},
            {{ 0.75f,  0.00f, 0.0f}, {0.5f, 1.0f}}
        }};
    }

    constexpr uint32_t TestPrimitiveCount = 80;
    constexpr uint32_t TestComputeGroupCount = 4096;
    constexpr uint32_t TestTargetWidth = 512;
    constexpr uint32_t TestTargetHeight = 512;

    constexpr const char* TestVertexShader = R"(
        cbuffer DrawParameters
        {
            float4x4 u_viewProjection;
            float4x4 u_worldTransform;
            float4 u_padding[1024];
        };

        struct VertexInput
        {
            float3 Position : POSITION;
            float2 UV : TEXCOORD0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float2 UV : TEXCOORD0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            float4 worldPosition = mul(float4(input.Position, 1.0), u_worldTransform);
            output.Position = mul(worldPosition, u_viewProjection);
            output.Position.x += u_padding[1023].x * 0.000001;
            output.UV = input.UV;
            return output;
        }
    )";

    constexpr const char* TestFragmentShader = R"(
        Texture2D<float4> u_baseColorTexture;
        SamplerState u_baseColorSampler;

        struct PixelInput
        {
            float4 Position : SV_Position;
            float2 UV : TEXCOORD0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            // Exercise the normal sampled-texture path. The one-texel neutral
            // texture keeps the expected output uniform across the triangle.
            return u_baseColorTexture.Sample(u_baseColorSampler, input.UV);
        }
    )";

    constexpr const char* TestComputeShader = R"(
        RWStructuredBuffer<uint> u_Output;

        [shader("compute")]
        [numthreads(64, 1, 1)]
        void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
        {
            u_Output[dispatchThreadId.x] = dispatchThreadId.x + 1;
        }
    )";

    FTransform3f MakeWorldTransform(uint32_t Index)
    {
        const uint32_t Column = Index % 10;
        const uint32_t Row = Index / 10;
        constexpr float GridSpacing = 0.50f;

        FTransform3f Transform;
        // Positive pitch maps local +X to world +Z and local +Z to world -X.
        // This keeps the shared local-XY test triangle upright in the world YZ plane.
        Transform.Translation = FVector3f(
            5.0f,
            (static_cast<float>(Column) - 4.5f) * GridSpacing,
            (static_cast<float>(Row) - 3.5f) * GridSpacing);
        Transform.Rotation = FRotator3f(90.0f, 0.0f, 0.0f);
        Transform.Scale = FVector3f(0.28f, 0.28f, 1.0f);
        return Transform;
    }

    FMatrix4x4f MakeTestViewProjection(uint32_t DrawIndex)
    {
        // The offscreen stress target views the same world-space YZ grid head-on.
        // Row-vector mapping: clip.x <- world.y, clip.y <- world.z.
        FMatrix4x4f Matrix = FMatrix4x4f::Identity();
        Matrix.At(0, 0) = 0.0f;
        Matrix.At(1, 1) = 0.0f;
        Matrix.At(2, 2) = 0.0f;
        Matrix.At(1, 0) = 0.40f + static_cast<float>(DrawIndex) * 0.00002f;
        Matrix.At(2, 1) = 0.40f;
        Matrix.At(3, 2) = 0.50f;
        return Matrix;
    }

    bool ValidateTransformMath()
    {
        const auto IsNearlyEqual = [](const FVector3f& Actual, const FVector3f& Expected)
        {
            return (Actual - Expected).LengthSquared() <= 1.0e-5f;
        };

        const FVector3f Forward(1.0f, 0.0f, 0.0f);
        const FVector3f Right(0.0f, 1.0f, 0.0f);
        const FVector3f Up(0.0f, 0.0f, 1.0f);

        // Pin the public angle meanings independently of matrix conversion.
        const FRotator3f Pitch90(90.0f, 0.0f, 0.0f);
        const FRotator3f Yaw90(0.0f, 90.0f, 0.0f);
        const FRotator3f Roll90(0.0f, 0.0f, 90.0f);
        if (!IsNearlyEqual(FVector3f::RotateVector(Forward, Pitch90), Up)
            || !IsNearlyEqual(FVector3f::RotateVector(Right, Pitch90), Right)
            || !IsNearlyEqual(FVector3f::RotateVector(Up, Pitch90), -Forward)
            || !IsNearlyEqual(FVector3f::RotateVector(Forward, Yaw90), Right)
            || !IsNearlyEqual(FVector3f::RotateVector(Right, Yaw90), -Forward)
            || !IsNearlyEqual(FVector3f::RotateVector(Up, Yaw90), Up)
            || !IsNearlyEqual(FVector3f::RotateVector(Forward, Roll90), Forward)
            || !IsNearlyEqual(FVector3f::RotateVector(Right, Roll90), -Up)
            || !IsNearlyEqual(FVector3f::RotateVector(Up, Roll90), Right))
        {
            return false;
        }

        // Composition applies the local rotation first, then its parent.
        const FRotator3f LocalRotation(23.0f, -37.0f, 61.0f);
        const FRotator3f ParentRotation(-12.0f, 54.0f, 7.0f);
        const FRotator3f WorldRotation =
            FRotator3f::Compose(LocalRotation, ParentRotation);
        const FVector3f CompositionSample(0.5f, -1.0f, 2.0f);
        const FVector3f SequentiallyRotated = FVector3f::RotateVector(
            FVector3f::RotateVector(CompositionSample, LocalRotation), ParentRotation);
        if (!IsNearlyEqual(
                FVector3f::RotateVector(CompositionSample, WorldRotation),
                SequentiallyRotated))
        {
            return false;
        }

        FTransform3f Transform;
        Transform.Translation = FVector3f(5.0f, -2.0f, 3.0f);
        Transform.Rotation = FRotator3f(17.0f, 90.0f, -11.0f);
        Transform.Scale = FVector3f(2.0f, 3.0f, 4.0f);

        const FMatrix4x4f Matrix = Transform.ToMatrix();
        if (!Matrix.IsAffine())
            return false;

        const FVector3f Samples[] = {
            FVector3f::ZeroVector,
            Forward,
            Right,
            Up,
            FVector3f(0.25f, -0.75f, 1.5f)
        };
        for (const FVector3f& Sample : Samples)
        {
            if (!IsNearlyEqual(
                    Transform.TransformPosition(Sample),
                    Matrix.TransformPosition(Sample)))
            {
                return false;
            }
        }

        const FVector3f Vector(0.5f, -1.0f, 2.0f);
        return IsNearlyEqual(
            Transform.TransformVector(Vector),
            Matrix.TransformVector(Vector));
    }

    FShaderProgramSourceDesc MakeGraphicsProgramSource()
    {
        FShaderProgramSourceDesc Desc;
        Desc.VertexSource = TestVertexShader;
        Desc.FragmentSource = TestFragmentShader;
        Desc.VertexEntryPoint = "VSMain";
        Desc.FragmentEntryPoint = "PSMain";
        Desc.DebugName = "RenderTestSharedGraphicsProgram";
        Desc.bKeepIntermediate = true;
        return Desc;
    }
}

RRenderTestEngine::~RRenderTestEngine() = default;

void RRenderTestEngine::Init()
{
    RDefaultEngine::Init();

    if (!InitializeRenderTests())
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Render test initialization failed.");
        RequestExit(1);
        return;
    }

    bRenderTestsInitialized = true;
    TELOS_LOG(LogCore, Info,
        "[RenderTest] Initialized {} shared-program scene primitives and two offscreen stress targets. "
        "Optional compute/copy checks report their results separately.",
        TestPrimitives.Num());
}

bool RRenderTestEngine::InitializeRenderTests()
{
    if (!ValidateTransformMath())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Core transform-to-matrix invariants failed.");
        return false;
    }

    if (!GetRenderDevice() || !GetRenderDevice()->IsInitialized()
        || !GetShaderProgramFactory() || !GetWorld())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] The engine, render device, shader factory or active world is unavailable.");
        return false;
    }

    if (!InitializeGraphicsResources())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Graphics resource setup failed; primitive creation was not attempted.");
        return false;
    }

    if (!CreatePrimitiveGrid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Primitive-grid creation failed after {} of {} primitives.",
            TestPrimitives.Num(), TestPrimitiveCount);
        return false;
    }

    if (!InitializeComputeTest())
        TELOS_LOG(LogCore, Warning, "[RenderTest] Compute test setup failed; graphics stress tests will continue.");
    if (!RunCopyQueueTest())
        TELOS_LOG(LogCore, Warning, "[RenderTest] Copy queue test failed; graphics stress tests will continue.");
    return true;
}

bool RRenderTestEngine::CreateTestProgram(FShaderProgram& OutProgram)
{
    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* ShaderFactory = GetShaderProgramFactory();
    if (!Device || !ShaderFactory)
        return false;

    const FShaderProgramSourceDesc Source = MakeGraphicsProgramSource();
    if (!ShaderFactory->CreateProgram(*Device, Source, OutProgram)
        || !OutProgram.IsValid())
    {
        return false;
    }

    for (const FShaderProgramParameter& Parameter : OutProgram.GetParameters())
    {
        TELOS_LOG(LogCore, Info,
            "[RenderTest/Shader] Parameter '{}' kind={} binding={} slot={} stages={} used={} type='{}'.",
            Parameter.Name.CStr(),
            static_cast<uint32_t>(Parameter.Kind),
            Parameter.BindingIndex,
            Parameter.BindingSlot,
            Parameter.StageMask,
            Parameter.bUsed,
            Parameter.TypeName.CStr());
    }

    for (const FShaderCombinedSampler& Combined : OutProgram.GetCombinedSamplers())
    {
        TELOS_LOG(LogCore, Info,
            "[RenderTest/Shader] Combined sampler texture='{}' sampler='{}' combined='{}'.",
            Combined.TextureName.CStr(),
            Combined.SamplerName.CStr(),
            Combined.CombinedName.CStr());
    }

    return true;
}

bool RRenderTestEngine::CreateTestTexture(FTexture& OutTexture)
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    FTextureDesc Desc;
    Desc.Width = 1;
    Desc.Height = 1;
    Desc.Format = EPixelFormat::RGBA8;
    if (!OutTexture.Create(*Device, Desc))
        return false;

    constexpr std::array<uint8_t, 4> Texel{{192, 192, 192, 255}};
    return OutTexture.Update(0, 0, 0, 1, 1, Texel.data(),
        static_cast<uint32_t>(Texel.size()));
}

bool RRenderTestEngine::InitializeGraphicsResources()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    TestVertexBuffer = MakeShared<FVertexBuffer>();
    TestIndexBuffer = MakeShared<FIndexBuffer>();
    TestProgram = MakeShared<FShaderProgram>();
    TestTexture = MakeShared<FTexture>();
    OffscreenTargetA = MakeUnique<FRenderTargetResource>();
    OffscreenTargetB = MakeUnique<FRenderTargetResource>();

    constexpr auto Vertices = MakeTestTriangleVertices();
    const std::array<uint16_t, 3> Indices{{0, 1, 2}};

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.DebugName = "RenderTestSharedTriangleVertices";
    VertexDesc.Size = static_cast<uint32_t>(sizeof(Vertices));
    VertexDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FRenderTestVertex));
    VertexDesc.Layout.AttributeCount = 2;
    VertexDesc.Layout.Attributes[0] = {
        ERenderVertexElement::Position,
        ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Position))
    };
    VertexDesc.Layout.Attributes[1] = {
        ERenderVertexElement::TexCoord0,
        ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV))
    };

    FRenderIndexBufferDesc IndexDesc;
    IndexDesc.DebugName = "RenderTestSharedTriangleIndices";
    IndexDesc.Size = static_cast<uint32_t>(sizeof(Indices));

    FRenderTargetResourceDesc TargetDesc;
    TargetDesc.Width = TestTargetWidth;
    TargetDesc.Height = TestTargetHeight;
    TargetDesc.ColorFormat = EPixelFormat::RGBA8;

    bool bResourcesCreated = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &VertexDesc, Vertices, &IndexDesc, Indices, &TargetDesc, &bResourcesCreated]()
        {
            bResourcesCreated = Device->ExecuteRHICommand(
                [this, &VertexDesc, Vertices, &IndexDesc, Indices, &TargetDesc](IRHIDevice&)
                {
                    if (!TestVertexBuffer->Create(*GetRenderDevice(), VertexDesc, Vertices.data()))
                    {
                        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to create the shared vertex buffer.");
                        return false;
                    }
                    if (!TestIndexBuffer->Create(*GetRenderDevice(), IndexDesc, Indices.data()))
                    {
                        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to create the shared index buffer.");
                        return false;
                    }
                    if (!CreateTestProgram(*TestProgram))
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Failed to compile or create graphics program '{}'.",
                            "RenderTestSharedGraphicsProgram");
                        return false;
                    }
                    if (!CreateTestTexture(*TestTexture))
                    {
                        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to create or upload the shared test texture.");
                        return false;
                    }
                    if (!OffscreenTargetA->Create(*GetRenderDevice(), TargetDesc))
                    {
                        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to create offscreen target A ({}x{}).",
                            TargetDesc.Width, TargetDesc.Height);
                        return false;
                    }
                    if (!OffscreenTargetB->Create(*GetRenderDevice(), TargetDesc))
                    {
                        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to create offscreen target B ({}x{}).",
                            TargetDesc.Width, TargetDesc.Height);
                        return false;
                    }
                    return true;
                });
        });

    if (!bRenderThreadExecuted)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Could not execute graphics resource creation on the Render Thread.");
        return false;
    }
    if (!bResourcesCreated)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] The RHI resource-creation command failed; see the first resource error above.");
        return false;
    }

    FShaderUniformDesc ViewProjectionDesc;
    ViewProjectionDesc.Name = "u_viewProjection";
    FShaderUniformDesc WorldTransformDesc;
    WorldTransformDesc.Name = "u_worldTransform";
    FShaderUniformDesc SamplerDesc;
    SamplerDesc.Name = "u_baseColorSampler";

    if (!ViewProjectionUniform.Create(ViewProjectionDesc))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to initialize uniform '{}'.",
            ViewProjectionDesc.Name.CStr());
        return false;
    }
    if (!WorldTransformUniform.Create(WorldTransformDesc))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to initialize uniform '{}'.",
            WorldTransformDesc.Name.CStr());
        return false;
    }
    if (!BaseColorSampler.Create(SamplerDesc))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to initialize sampler '{}'.",
            SamplerDesc.Name.CStr());
        return false;
    }
    return true;
}

bool RRenderTestEngine::CreatePrimitiveGrid()
{
    RWorld* World = GetWorld();
    if (!World || !TestVertexBuffer.IsValid() || !TestIndexBuffer.IsValid()
        || !TestProgram.IsValid() || !TestTexture.IsValid())
    {
        return false;
    }

    FRenderPipelineState PipelineState;
    PipelineState.CullMode = ERenderCullMode::None;
    PipelineState.bDepthTest = false;
    PipelineState.bDepthWrite = false;

    for (uint32_t Index = 0; Index < TestPrimitiveCount; ++Index)
    {
        WObject* Owner = World->SpawnObject<WObject>();
        if (!Owner)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to spawn owner object for primitive {}.", Index);
            return false;
        }

        WPrimitiveComponent* Primitive = NewObject<WPrimitiveComponent>(Owner);
        if (!Primitive)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to construct primitive component {}.", Index);
            return false;
        }

        if (!Primitive->SetViewProjectionUniformName("u_viewProjection"))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to configure view-projection uniform for primitive {}.", Index);
            return false;
        }

        const FTransform3f WorldTransform = MakeWorldTransform(Index);

        Primitive->SetVertexBuffer(TestVertexBuffer);
        Primitive->SetIndexBuffer(TestIndexBuffer);
        Primitive->SetProgram(TestProgram);
        Primitive->SetWorldTransformUniform(WorldTransformUniform);
        Primitive->SetBaseColor(BaseColorSampler, TestTexture);
        Primitive->SetPipelineState(PipelineState);
        Primitive->SetIndexedGeometryRange(3);
        Primitive->SetWorldTransform(WorldTransform);
        TestPrimitives.Add(Primitive);
    }

    return TestPrimitives.Num() == static_cast<int32_t>(TestPrimitiveCount);
}

bool RRenderTestEngine::InitializeComputeTest()
{
    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* ShaderFactory = GetShaderProgramFactory();
    if (!Device || !ShaderFactory)
        return false;

    bool bComputeSupported = false;
    bool bCapabilityQuerySucceeded = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, &bComputeSupported, &bCapabilityQuerySucceeded]()
        {
            bCapabilityQuerySucceeded = Device->ExecuteRHICommand(
                [&bComputeSupported](IRHIDevice& RHI)
                {
                    bComputeSupported = RHI.GetCapabilities().bComputeShaders;
                    return true;
                });
        });
    if (!bRenderThreadExecuted || !bCapabilityQuerySucceeded)
        return false;

    if (!bComputeSupported)
    {
        TELOS_LOG(LogCore, Warning, "[RenderTest] Compute shaders are unsupported; compute test skipped.");
        return true;
    }

    TSharedPtr<FShaderProgram> Program = MakeShared<FShaderProgram>();
    TSharedPtr<FStorageBuffer> OutputBuffer = MakeShared<FStorageBuffer>();
    ComputePass = MakeUnique<FComputePass>();

    FShaderProgramSourceDesc Source;
    Source.ComputeSource = TestComputeShader;
    Source.ComputeEntryPoint = "CSMain";
    Source.DebugName = "RenderTestComputeProgram";
    Source.bKeepIntermediate = true;

    bool bSubmitted = false;
    const bool bInitialized = ExecuteRenderThreadCommand(
        [this, Device, &Program, &OutputBuffer, &Source, ShaderFactory, &bSubmitted]()
        {
            bSubmitted = Device->ExecuteRHICommand(
                [this, &Program, &OutputBuffer, &Source, ShaderFactory](IRHIDevice&)
                {
                    FRHIStorageBufferDesc BufferDesc;
                    BufferDesc.Size = static_cast<uint64_t>(TestComputeGroupCount) * 64u * sizeof(uint32_t);
                    BufferDesc.DebugName = "RenderTestComputeOutput";

                    if (!ShaderFactory->CreateProgram(*GetRenderDevice(), Source, *Program)
                        || !Program->IsValid()
                        || !OutputBuffer->Create(*GetRenderDevice(), BufferDesc)
                        || !ComputePass->Create(*GetRenderDevice(), "RenderTestComputePass")
                        || !ComputePass->Begin()
                        || !ComputePass->BindProgram(Program))
                    {
                        return false;
                    }

                    const FShaderProgramParameter* OutputParameter = Program->FindParameter("u_Output");
                    if (!OutputParameter
                        || !ComputePass->BindStorageBuffer(0, OutputParameter->BindingIndex, OutputBuffer)
                        || !ComputePass->Dispatch(TestComputeGroupCount, 1, 1)
                        || !ComputePass->End())
                    {
                        return false;
                    }

                    // Drop all external ownership before Begin waits the submitted
                    // dispatch fence. FComputePass must be the sole resource owner.
                    Program.Reset();
                    OutputBuffer.Reset();

                    if (!ComputePass->Begin())
                        return false;
                    return ComputePass->End();
                });
        });

    if (!bInitialized || !bSubmitted)
    {
        // A failed setup may still have created native program/buffer objects.
        // Destroy every partial object on the same Render/RHI owner as creation.
        bool bCleanupSucceeded = false;
        const bool bCleanupExecuted = ExecuteRenderThreadCommand(
            [this, Device, &Program, &OutputBuffer, &bCleanupSucceeded]()
            {
                bCleanupSucceeded = Device->ExecuteRHICommand(
                    [this, &Program, &OutputBuffer](IRHIDevice&)
                    {
                        ComputePass.Reset();
                        Program.Reset();
                        OutputBuffer.Reset();
                        return true;
                    });
            });
        if (!bCleanupExecuted || !bCleanupSucceeded)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest] Failed to marshal partial compute-test cleanup to the Render Thread.");
        }
        return false;
    }

    TELOS_LOG(LogCore, Info,
        "[RenderTest] Compute dispatch completed with shared owners released only after its submission fence.");
    return true;
}

bool RRenderTestEngine::RunCopyQueueTest()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    bool bCopyQueueSkipped = false;
    bool bCopied = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, &bCopyQueueSkipped, &bCopied]()
        {
            bCopied = Device->ExecuteRHICommand([&bCopyQueueSkipped](IRHIDevice& RHI)
            {
                IRHICommandQueue* CopyQueue = RHI.GetCommandQueue(ERHICommandQueueType::Copy);
                if (!CopyQueue)
                {
                    bCopyQueueSkipped = true;
                    TELOS_LOG(LogCore, Warning, "[RenderTest] No copy queue is exposed by this RHI; copy test skipped.");
                    return true;
                }

                constexpr uint64_t ByteCount = 1024ull * 1024ull;
                std::vector<uint8_t> SourceBytes(static_cast<size_t>(ByteCount));
                std::vector<uint8_t> ReadbackBytes(static_cast<size_t>(ByteCount));
                for (uint32_t Index = 0; Index < ByteCount; ++Index)
                    SourceBytes[Index] = static_cast<uint8_t>((Index * 37u + 11u) & 0xffu);

                FRHIBufferCreateDesc SourceDesc;
                SourceDesc.Size = ByteCount;
                SourceDesc.Usage = ERHIBufferUsageFlags::TransferSource;
                SourceDesc.bHostVisible = true;
                SourceDesc.DebugName = "RenderTestCopySource";

                FRHIBufferCreateDesc DestinationDesc;
                DestinationDesc.Size = ByteCount;
                DestinationDesc.Usage =
                    ERHIBufferUsageFlags::TransferDestination | ERHIBufferUsageFlags::TransferSource;
                DestinationDesc.bHostReadable = true;
                DestinationDesc.DebugName = "RenderTestCopyReadback";

                TUniquePtr<IRHIBuffer> Source = RHI.CreateBuffer(SourceDesc, SourceBytes.data());
                TUniquePtr<IRHIBuffer> Destination = RHI.CreateBuffer(DestinationDesc);
                TUniquePtr<IRHICommandAllocator> Allocator =
                    RHI.CreateCommandAllocator(ERHICommandQueueType::Copy);
                if (!Source.IsValid() || !Destination.IsValid() || !Allocator.IsValid())
                    return false;

                TUniquePtr<IRHICommandList> CommandList =
                    RHI.CreateCommandList(ERHICommandQueueType::Copy, *Allocator);
                TUniquePtr<IRHIFence> Fence = RHI.CreateFence();
                if (!CommandList.IsValid() || !Fence.IsValid() || !CommandList->Begin())
                    return false;

                FRHIResourceBarrierDesc InitialBarriers[2];
                InitialBarriers[0].Resource = Source.Get();
                InitialBarriers[0].Before = ERHIResourceState::Common;
                InitialBarriers[0].After = ERHIResourceState::CopySource;
                InitialBarriers[1].Resource = Destination.Get();
                InitialBarriers[1].Before = ERHIResourceState::Common;
                InitialBarriers[1].After = ERHIResourceState::CopyDestination;

                FRHIResourceBarrierDesc ReadbackBarrier;
                ReadbackBarrier.Resource = Destination.Get();
                ReadbackBarrier.Before = ERHIResourceState::CopyDestination;
                ReadbackBarrier.After = ERHIResourceState::CopySource;

                if (!CommandList->ResourceBarrier(InitialBarriers, 2)
                    || !CommandList->CopyBuffer(*Destination, 0, *Source, 0, ByteCount)
                    || !CommandList->ResourceBarrier(&ReadbackBarrier, 1)
                    || !CommandList->End())
                {
                    return false;
                }

                FRHIQueueSubmitDesc SubmitDesc;
                SubmitDesc.CommandLists.Add(CommandList.Get());
                FRHIQueueFencePoint Signal;
                Signal.Fence = Fence.Get();
                Signal.Value = 1;
                SubmitDesc.Signals.Add(Signal);
                if (!RHIIsSuccess(CopyQueue->Submit(SubmitDesc)))
                    return false;

                // Exercise backend retirement: the source wrapper is released while its
                // submitted copy still references the native resource.
                Source.Reset();

                if (!RHIIsSuccess(Fence->Wait(1, UINT64_MAX)))
                {
                    RHI.WaitIdle();
                    return false;
                }

                if (!Destination->Readback(0, ReadbackBytes.data(), ByteCount))
                    return false;

                for (uint32_t Index = 0; Index < ByteCount; ++Index)
                    if (ReadbackBytes[Index] != SourceBytes[Index])
                        return false;

                return true;
            });
        });

    if (!bRenderThreadExecuted)
        bCopied = false;

    if (!bCopied)
        TELOS_LOG(LogCore, Warning, "[RenderTest] Copy-queue buffer transfer/readback test failed.");
    else if (!bCopyQueueSkipped)
        TELOS_LOG(LogCore, Info, "[RenderTest] Copy-queue transfer and in-flight source retirement passed.");
    return bCopied;
}

bool RRenderTestEngine::RenderOffscreenTarget(FRenderTargetResource& Target, uint32_t DrawCount)
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device || !TestVertexBuffer.IsValid() || !TestIndexBuffer.IsValid()
        || !TestProgram.IsValid() || !TestTexture.IsValid() || !Target.IsValid())
    {
        return false;
    }

    bool bSubmitted = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Target, DrawCount, &bSubmitted]()
        {
            bSubmitted = Device->ExecuteRHICommand(
                [this, &Target, DrawCount](IRHIDevice&)
                {
                    if (!Target.BeginFrame())
                        return false;

                    FRenderPass* Pass = Target.GetPrimaryPass();
                    if (!Pass)
                    {
                        Target.EndFrame();
                        return false;
                    }

                    Pass->SetClearColor(FLinearColor(0.025f, 0.035f, 0.05f, 1.0f));
                    if (!Pass->Begin(Target, Target.GetRect()))
                    {
                        Target.EndFrame();
                        return false;
                    }

                    FRenderPipelineState PipelineState;
                    PipelineState.CullMode = ERenderCullMode::None;
                    PipelineState.bDepthTest = false;
                    PipelineState.bDepthWrite = false;
                    Pass->SetPipelineState(PipelineState);

                    bool bDrawsSucceeded = true;
                    for (uint32_t Index = 0; Index < DrawCount; ++Index)
                    {
                        const FMatrix4x4f ViewProjection = MakeTestViewProjection(Index);
                        const FMatrix4x4f WorldTransform = MakeWorldTransform(Index).ToMatrix();

                        Pass->BindVertexBuffer(TestVertexBuffer);
                        Pass->BindIndexBuffer(TestIndexBuffer);
                        Pass->BindProgram(TestProgram);
                        if (!Pass->SetUniform(ViewProjectionUniform, &ViewProjection, 1)
                            || !Pass->SetUniform(WorldTransformUniform, &WorldTransform, 1))
                        {
                            bDrawsSucceeded = false;
                            break;
                        }

                        Pass->BindTexture(0, BaseColorSampler, TestTexture);
                        if (!Pass->DrawIndexed(3, 0))
                        {
                            bDrawsSucceeded = false;
                            break;
                        }
                    }

                    const bool bPassSubmitted = Pass->End();
                    const bool bFrameEnded = Target.EndFrame();
                    return bDrawsSucceeded && bPassSubmitted && bFrameEnded;
                });
        });

    return bRenderThreadExecuted && bSubmitted;
}

bool RRenderTestEngine::ValidateOffscreenReadback(FRenderTargetResource& Target)
{
    FRenderDevice* Device = GetRenderDevice();
    FTexture* ColorTexture = Target.GetColorTexture();
    if (!Device || !ColorTexture || !ColorTexture->GetRHITexture())
        return false;

    bool bReadbackValid = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Target, ColorTexture, &bReadbackValid]()
        {
            bReadbackValid = Device->ExecuteRHICommand(
                [this, &Target, ColorTexture](IRHIDevice& RHI)
                {
                    IRHICommandQueue* CopyQueue =
                        RHI.GetCommandQueue(ERHICommandQueueType::Copy);
                    IRHITexture* TestTextureResource =
                        TestTexture.IsValid() ? TestTexture->GetRHITexture() : nullptr;
                    if (!CopyQueue || !TestTextureResource)
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Copy queue or source test texture unavailable; required readback cannot run.");
                        return false;
                    }

                    constexpr uint32_t BytesPerPixel = 4; // Test target is RGBA8.
                    const uint64_t MinimumRowPitch =
                        static_cast<uint64_t>(Target.GetWidth()) * BytesPerPixel;
                    const uint32_t RowAlignment = std::max(
                        1u, RHI.GetCapabilities().TextureTransferRowPitchAlignment);
                    const uint64_t RowPitch =
                        ((MinimumRowPitch + RowAlignment - 1) / RowAlignment) * RowAlignment;
                    const uint32_t SliceAlignment = std::max(
                        1u, RHI.GetCapabilities().TextureTransferSlicePitchAlignment);
                    const uint64_t MinimumSlicePitch = RowPitch * Target.GetHeight();
                    const uint64_t SlicePitch =
                        ((MinimumSlicePitch + SliceAlignment - 1) / SliceAlignment) * SliceAlignment;
                    if (RowPitch > UINT32_MAX || SlicePitch > UINT32_MAX)
                        return false;

                    FRHITextureDataLayout Layout;
                    Layout.RowPitch = static_cast<uint32_t>(RowPitch);
                    Layout.SlicePitch = static_cast<uint32_t>(SlicePitch);

                    FRHITextureRegion Region;
                    Region.Width = Target.GetWidth();
                    Region.Height = Target.GetHeight();
                    Region.Depth = 1;

                    FRHIBufferCreateDesc ReadbackDesc;
                    ReadbackDesc.Size = SlicePitch;
                    ReadbackDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
                    ReadbackDesc.bHostReadable = true;
                    ReadbackDesc.DebugName = "RenderTestOffscreenReadback";

                    const uint64_t TextureRowPitch =
                        ((BytesPerPixel + RowAlignment - 1) / RowAlignment) * RowAlignment;
                    const uint64_t TextureSlicePitch =
                        ((TextureRowPitch + SliceAlignment - 1) / SliceAlignment) * SliceAlignment;
                    if (TextureRowPitch > UINT32_MAX || TextureSlicePitch > UINT32_MAX)
                        return false;

                    FRHITextureDataLayout TestTextureLayout;
                    TestTextureLayout.RowPitch = static_cast<uint32_t>(TextureRowPitch);
                    TestTextureLayout.SlicePitch = static_cast<uint32_t>(TextureSlicePitch);

                    FRHITextureRegion TestTextureRegion;
                    TestTextureRegion.Width = 1;
                    TestTextureRegion.Height = 1;
                    TestTextureRegion.Depth = 1;

                    FRHIBufferCreateDesc TestTextureReadbackDesc;
                    TestTextureReadbackDesc.Size = TextureSlicePitch;
                    TestTextureReadbackDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
                    TestTextureReadbackDesc.bHostReadable = true;
                    TestTextureReadbackDesc.DebugName = "RenderTestSourceTextureReadback";

                    TUniquePtr<IRHIBuffer> ReadbackBuffer = RHI.CreateBuffer(ReadbackDesc);
                    TUniquePtr<IRHIBuffer> TestTextureReadbackBuffer =
                        RHI.CreateBuffer(TestTextureReadbackDesc);
                    TUniquePtr<IRHICommandAllocator> Allocator =
                        RHI.CreateCommandAllocator(ERHICommandQueueType::Copy);
                    if (!ReadbackBuffer.IsValid() || !TestTextureReadbackBuffer.IsValid()
                        || !Allocator.IsValid())
                        return false;

                    TUniquePtr<IRHICommandList> CommandList =
                        RHI.CreateCommandList(ERHICommandQueueType::Copy, *Allocator);
                    TUniquePtr<IRHIFence> Fence = RHI.CreateFence();
                    IRHITexture* SourceTexture = ColorTexture->GetRHITexture();
                    if (!CommandList.IsValid() || !Fence.IsValid() || !SourceTexture
                        || !CommandList->Begin())
                    {
                        return false;
                    }

                    FRHIResourceBarrierDesc ToCopySource;
                    ToCopySource.Resource = SourceTexture;
                    ToCopySource.Before = ERHIResourceState::ShaderResource;
                    ToCopySource.After = ERHIResourceState::CopySource;

                    FRHIResourceBarrierDesc BackToShaderResource;
                    BackToShaderResource.Resource = SourceTexture;
                    BackToShaderResource.Before = ERHIResourceState::CopySource;
                    BackToShaderResource.After = ERHIResourceState::ShaderResource;

                    FRHIResourceBarrierDesc TestTextureToCopySource;
                    TestTextureToCopySource.Resource = TestTextureResource;
                    TestTextureToCopySource.Before = ERHIResourceState::ShaderResource;
                    TestTextureToCopySource.After = ERHIResourceState::CopySource;

                    FRHIResourceBarrierDesc TestTextureBackToShaderResource;
                    TestTextureBackToShaderResource.Resource = TestTextureResource;
                    TestTextureBackToShaderResource.Before = ERHIResourceState::CopySource;
                    TestTextureBackToShaderResource.After = ERHIResourceState::ShaderResource;

                    if (!CommandList->ResourceBarrier(&ToCopySource, 1)
                        || !CommandList->ResourceBarrier(&TestTextureToCopySource, 1)
                        || !CommandList->CopyTextureToBuffer(
                            *ReadbackBuffer, Layout, *SourceTexture, Region)
                        || !CommandList->CopyTextureToBuffer(
                            *TestTextureReadbackBuffer, TestTextureLayout,
                            *TestTextureResource, TestTextureRegion)
                        || !CommandList->ResourceBarrier(&BackToShaderResource, 1)
                        || !CommandList->ResourceBarrier(&TestTextureBackToShaderResource, 1)
                        || !CommandList->End())
                    {
                        return false;
                    }

                    FRHIQueueSubmitDesc SubmitDesc;
                    SubmitDesc.CommandLists.Add(CommandList.Get());

                    IRHIFence* GraphicsFence = GetRenderDevice()->GetGraphicsRetirementFence();
                    const uint64_t GraphicsValue =
                        GetRenderDevice()->GetLastGraphicsRetirementValue();
                    if (GraphicsFence && GraphicsValue)
                    {
                        FRHIQueueFencePoint GraphicsWait;
                        GraphicsWait.Fence = GraphicsFence;
                        GraphicsWait.Value = GraphicsValue;
                        SubmitDesc.Waits.Add(GraphicsWait);
                    }
                    else
                    {
                        // The global timeline is optional. Preserve correctness with the
                        // device-wide fallback before reading the color attachment.
                        RHI.WaitIdle();
                    }

                    FRHIQueueFencePoint Signal;
                    Signal.Fence = Fence.Get();
                    Signal.Value = 1;
                    SubmitDesc.Signals.Add(Signal);
                    if (!RHIIsSuccess(CopyQueue->Submit(SubmitDesc)))
                        return false;

                    if (!RHIIsSuccess(Fence->Wait(1, UINT64_MAX)))
                    {
                        RHI.WaitIdle();
                        return false;
                    }

                    std::vector<uint8_t> Pixels(static_cast<size_t>(SlicePitch));
                    std::vector<uint8_t> TestTexturePixels(static_cast<size_t>(TextureSlicePitch));
                    if (!ReadbackBuffer->Readback(0, Pixels.data(), SlicePitch)
                        || !TestTextureReadbackBuffer->Readback(
                            0, TestTexturePixels.data(), TextureSlicePitch))
                        return false;

                    const uint8_t SourceR = TestTexturePixels[0];
                    const uint8_t SourceG = TestTexturePixels[1];
                    const uint8_t SourceB = TestTexturePixels[2];
                    const uint8_t SourceA = TestTexturePixels[3];
                    const bool bSourceTextureIsNeutralGray =
                        SourceR == 192 && SourceG == 192 && SourceB == 192 && SourceA == 255;
                    TELOS_LOG(LogCore, Info,
                        "[RenderTest] Source texture GPU readback: RGBA={} {} {} {}; expected 192 192 192 255 (valid={}).",
                        SourceR, SourceG, SourceB, SourceA, bSourceTextureIsNeutralGray);

                    uint64_t ColoredPixelCount = 0;
                    uint8_t MinColor[3] = { 255, 255, 255 };
                    uint8_t MaxColor[3] = { 0, 0, 0 };
                    uint32_t MinX = Target.GetWidth();
                    uint32_t MinY = Target.GetHeight();
                    uint32_t MaxX = 0;
                    uint32_t MaxY = 0;
                    for (uint32_t Y = 0; Y < Target.GetHeight(); ++Y)
                    {
                        for (uint32_t X = 0; X < Target.GetWidth(); ++X)
                        {
                            const size_t Offset = static_cast<size_t>(Y) * Layout.RowPitch
                                + static_cast<size_t>(X) * BytesPerPixel;
                            const uint8_t R = Pixels[Offset + 0];
                            const uint8_t G = Pixels[Offset + 1];
                            const uint8_t B = Pixels[Offset + 2];
                            if (R > 32 || G > 32 || B > 32)
                            {
                                ++ColoredPixelCount;
                                MinColor[0] = std::min(MinColor[0], R);
                                MinColor[1] = std::min(MinColor[1], G);
                                MinColor[2] = std::min(MinColor[2], B);
                                MaxColor[0] = std::max(MaxColor[0], R);
                                MaxColor[1] = std::max(MaxColor[1], G);
                                MaxColor[2] = std::max(MaxColor[2], B);
                                MinX = std::min(MinX, X);
                                MinY = std::min(MinY, Y);
                                MaxX = std::max(MaxX, X);
                                MaxY = std::max(MaxY, Y);
                            }
                        }
                    }

                    const uint32_t ColoredWidth =
                        ColoredPixelCount ? MaxX - MinX + 1 : 0;
                    const uint32_t ColoredHeight =
                        ColoredPixelCount ? MaxY - MinY + 1 : 0;
                    const bool bNeutralGrayOutput = ColoredPixelCount > 0
                        && MinColor[0] >= 188 && MaxColor[0] <= 196
                        && MinColor[1] >= 188 && MaxColor[1] <= 196
                        && MinColor[2] >= 188 && MaxColor[2] <= 196;
                    TELOS_LOG(LogCore, Info,
                        "[RenderTest] Offscreen readback found {} non-clear pixels in a {}x{} target; "
                        "colored bounds={}x{}, RGB range R={}..{}, G={}..{}, B={}..{} (expected neutral gray ~192).",
                        ColoredPixelCount, Target.GetWidth(), Target.GetHeight(),
                        ColoredWidth, ColoredHeight,
                        MinColor[0], MaxColor[0], MinColor[1], MaxColor[1],
                        MinColor[2], MaxColor[2]);

                    // Every covered fragment must sample the same 1x1 RGBA8 texel.
                    // A wider channel range therefore catches descriptor or shader
                    // interface errors that a simple non-clear-pixel count cannot see.
                    return bSourceTextureIsNeutralGray
                        && ColoredPixelCount >= 100
                        && ColoredWidth >= 250
                        && ColoredHeight >= 80
                        && bNeutralGrayOutput;
                });
        });

    if (!bRenderThreadExecuted || !bReadbackValid)
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Offscreen pixel readback did not validate the rendered workload.");
    return bReadbackValid;
}

bool RRenderTestEngine::ReplaceVertexBuffer()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    constexpr auto Vertices = MakeTestTriangleVertices();
    FRenderVertexBufferDesc Desc;
    Desc.DebugName = "RenderTestReplacementVertices";
    Desc.Size = static_cast<uint32_t>(sizeof(Vertices));
    Desc.Layout.Stride = static_cast<uint16_t>(sizeof(FRenderTestVertex));
    Desc.Layout.AttributeCount = 2;
    Desc.Layout.Attributes[0] = {
        ERenderVertexElement::Position, ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Position))};
    Desc.Layout.Attributes[1] = {
        ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV))};

    TSharedPtr<FVertexBuffer> Replacement = MakeShared<FVertexBuffer>();
    bool bCreated = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Replacement, &Desc, Vertices, &bCreated]()
        {
            bCreated = Device->ExecuteRHICommand([this, &Replacement, &Desc, Vertices](IRHIDevice&)
            {
                return Replacement->Create(*GetRenderDevice(), Desc, Vertices.data());
            });
        });
    if (!bRenderThreadExecuted || !bCreated)
        return false;

    for (WPrimitiveComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetVertexBuffer(Replacement);
    TestVertexBuffer = Replacement;
    TELOS_LOG(LogCore, Info, "[RenderTest] Replaced shared vertex buffer while prior frames may be in flight.");
    return true;
}

bool RRenderTestEngine::ReplaceIndexBuffer()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    const std::array<uint16_t, 3> Indices{{0, 1, 2}};
    FRenderIndexBufferDesc Desc;
    Desc.DebugName = "RenderTestReplacementIndices";
    Desc.Size = static_cast<uint32_t>(sizeof(Indices));

    TSharedPtr<FIndexBuffer> Replacement = MakeShared<FIndexBuffer>();
    bool bCreated = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Replacement, &Desc, Indices, &bCreated]()
        {
            bCreated = Device->ExecuteRHICommand([this, &Replacement, &Desc, Indices](IRHIDevice&)
            {
                return Replacement->Create(*GetRenderDevice(), Desc, Indices.data());
            });
        });
    if (!bRenderThreadExecuted || !bCreated)
        return false;

    for (WPrimitiveComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetIndexBuffer(Replacement);
    TestIndexBuffer = Replacement;
    TELOS_LOG(LogCore, Info, "[RenderTest] Replaced shared index buffer while prior frames may be in flight.");
    return true;
}

bool RRenderTestEngine::ReplaceTexture()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    TSharedPtr<FTexture> Replacement = MakeShared<FTexture>();
    bool bCreated = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Replacement, &bCreated]()
        {
            bCreated = Device->ExecuteRHICommand([this, &Replacement](IRHIDevice&)
            {
                return CreateTestTexture(*Replacement);
            });
        });
    if (!bRenderThreadExecuted || !bCreated)
        return false;

    for (WPrimitiveComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetBaseColor(BaseColorSampler, Replacement);
    TestTexture = Replacement;
    TELOS_LOG(LogCore, Info, "[RenderTest] Replaced shared texture while prior frames may be in flight.");
    return true;
}

bool RRenderTestEngine::ReplaceProgram()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    TSharedPtr<FShaderProgram> Replacement = MakeShared<FShaderProgram>();
    bool bCreated = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Replacement, &bCreated]()
        {
            bCreated = Device->ExecuteRHICommand([this, &Replacement](IRHIDevice&)
            {
                return CreateTestProgram(*Replacement);
            });
        });
    if (!bRenderThreadExecuted || !bCreated)
        return false;

    for (WPrimitiveComponent* Primitive : TestPrimitives)
        if (Primitive)
            Primitive->SetProgram(Replacement);
    TestProgram = Replacement;
    TELOS_LOG(LogCore, Info, "[RenderTest] Replaced shared shader program while prior frames may be in flight.");
    return true;
}

void RRenderTestEngine::Tick(const FFrameTime& FrameTime)
{
    RDefaultEngine::Tick(FrameTime);
    if (!bRenderTestsInitialized || !GetRenderDevice() || !GetRenderDevice()->IsInitialized())
        return;

    ++TestFrameNumber;

    if (OffscreenTargetA.IsValid())
    {
        if (!RenderOffscreenTarget(*OffscreenTargetA, TestPrimitiveCount))
        {
            TELOS_LOG(LogCore, Error, "[RenderTest] Offscreen target A failed to record or submit its draw workload.");
            RequestExit(1);
            return;
        }
        else if (TestFrameNumber == 1 && !bOffscreenReadbackValidated)
        {
            bOffscreenReadbackValidated = ValidateOffscreenReadback(*OffscreenTargetA);
            if (!bOffscreenReadbackValidated)
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderTest] Offscreen color validation failed; terminating the test run.");
                RequestExit(1);
                return;
            }
        }
    }

    if (OffscreenTargetB.IsValid()
        && !RenderOffscreenTarget(*OffscreenTargetB, TestPrimitiveCount))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Offscreen target B failed to record or submit its draw workload.");
        RequestExit(1);
        return;
    }

    if (TestFrameNumber == 4)
    {
        TELOS_LOG(LogCore, Info,
            "[RenderTest] Both offscreen targets completed a full three-slot frame-ring wrap.");
    }

    if (TestFrameNumber == 4 && ComputePass.IsValid())
    {
        bool bComputeFencePassed = false;
        const bool bRenderThreadExecuted = ExecuteRenderThreadCommand([this, &bComputeFencePassed]()
        {
            bComputeFencePassed = GetRenderDevice()->ExecuteRHICommand([this](IRHIDevice&)
            {
                if (!ComputePass->Begin())
                    return false;
                return ComputePass->End();
            });
        });
        bComputeFencePassed = bComputeFencePassed && bRenderThreadExecuted;
        if (bComputeFencePassed)
            TELOS_LOG(LogCore, Info, "[RenderTest] Compute resource retention fence completed.");
        else
            TELOS_LOG(LogCore, Warning, "[RenderTest] Compute resource retention fence failed.");
    }

    if (TestFrameNumber == 2 && !ReplaceVertexBuffer())
        TELOS_LOG(LogCore, Warning, "[RenderTest] Vertex buffer replacement failed.");
    if (TestFrameNumber == 3 && !ReplaceIndexBuffer())
        TELOS_LOG(LogCore, Warning, "[RenderTest] Index buffer replacement failed.");
    if (TestFrameNumber == 4 && !ReplaceTexture())
        TELOS_LOG(LogCore, Warning, "[RenderTest] Texture replacement failed.");
    if (TestFrameNumber == 5 && !ReplaceProgram())
        TELOS_LOG(LogCore, Warning, "[RenderTest] Program replacement failed.");
}

void RRenderTestEngine::Shutdown()
{
    bRenderTestsInitialized = false;
    TestPrimitives.Empty();

    if (GetRenderDevice() && GetRenderDevice()->IsInitialized())
    {
        ExecuteRenderThreadCommand([this]()
        {
            if (FRenderDevice* Device = GetRenderDevice())
            {
                Device->ExecuteRHICommand([this](IRHIDevice&)
                {
                    ComputePass.Reset();
                    OffscreenTargetA.Reset();
                    OffscreenTargetB.Reset();
                    return true;
                });
            }
        });
    }

    // World scenes still retain the component resources here. Their teardown in
    // RDefaultEngine/REngine drains graphics work before the RHI device is destroyed.
    TestTexture.Reset();
    TestProgram.Reset();
    TestIndexBuffer.Reset();
    TestVertexBuffer.Reset();

    RDefaultEngine::Shutdown();
}
