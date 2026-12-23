#include "RenderTest/RenderTestEngine.h"
#include "RenderTestScene.h"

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
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

namespace
{
    struct FRenderTestVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };

    constexpr std::array<FRenderTestVertex, 3> MakeTestTriangleVertices()
    {
        // The triangle is authored in local XY with its apex along +X and its
        // base spanning local Y. Positive 90-degree pitch maps its apex to +Z.
        return {{
            {{-0.75f, -0.75f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0.0f, 0.0f}, {255, 92, 126, 255}},
            {{-0.75f,  0.75f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f}, {92, 255, 164, 255}},
            {{ 0.75f,  0.00f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {0.5f, 1.0f}, {104, 142, 255, 255}}
        }};
    }

    // The scene stress workload is intentionally adversarial: unique geometry ranges
    // alternate with repeated ranges so compatible instances are scattered throughout
    // the original scene order instead of arriving in contiguous batches.
    constexpr uint32_t TestPrimitiveCount = 16384;
    constexpr uint32_t TestOffscreenDrawCount = 80;
    constexpr uint32_t TestUniqueDrawCount = TestPrimitiveCount / 2;
    constexpr uint32_t TestInterleavedBatchVariantCount = 128;
    constexpr uint32_t TestInterleavedBatchPrimitiveCount = TestPrimitiveCount / 2;
    constexpr uint32_t TestInterleavedBatchInstancesPerVariant =
        TestInterleavedBatchPrimitiveCount / TestInterleavedBatchVariantCount;
    constexpr uint32_t TestIndexTriangleCount =
        TestUniqueDrawCount + TestInterleavedBatchVariantCount;
    constexpr uint32_t TestIndexCount = TestIndexTriangleCount * 3;
    static_assert(TestPrimitiveCount % 2 == 0);
    static_assert(TestInterleavedBatchPrimitiveCount % TestInterleavedBatchVariantCount == 0);
    constexpr uint32_t TestComputeGroupCount = 4096;
    constexpr uint32_t TestTargetWidth = 512;
    constexpr uint32_t TestTargetHeight = 512;

    std::array<uint16_t, TestIndexCount> MakeTestIndexBufferData()
    {
        std::array<uint16_t, TestIndexCount> Indices{};
        for (uint32_t TriangleIndex = 0; TriangleIndex < TestIndexTriangleCount; ++TriangleIndex)
        {
            const uint32_t FirstIndex = TriangleIndex * 3;
            Indices[FirstIndex + 0] = 0;
            Indices[FirstIndex + 1] = 1;
            Indices[FirstIndex + 2] = 2;
        }
        return Indices;
    }

    // Shared scene material: transformed geometry, vertex attributes, a
    // texture sampled in both shader stages, procedural flow/noise, lighting,
    // and time-driven color/opacity. Oversized buffer stress is opt-in.
    constexpr const char* TestVertexShader = R"(
        // ViewParameters is uploaded once per view and shared by all draws.
        cbuffer ViewParameters
        {
            float4x4 u_viewProjection;
            float u_time;
            float3 u_animationPadding;
        };

        // ObjectParameters stores the batch transforms; SV_InstanceID selects one.
        cbuffer ObjectParameters
        {
            float4x4 u_worldTransforms[80];
#if defined(TELOS_TEST_UNIFORM_ALLOCATOR_STRESS)
            float4 u_padding[1024];
#endif
        };

        Texture2D<float4> u_baseColorTexture;
        SamplerState u_baseColorSampler;

        struct VertexInput
        {
            float3 Position : POSITION;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
            uint InstanceId : SV_InstanceID;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float3 WorldPosition : TEXCOORD1;
            float3 WorldNormal : TEXCOORD2;
            float2 UV1 : TEXCOORD3;
            float2 UV0 : TEXCOORD0;
            float4 Color : COLOR0;
            float4 VertexLookup : COLOR1;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            float3 animatedPosition = input.Position;
            float phase = input.UV1.x * 6.28318
                + input.UV1.y * 3.2 + u_time * 1.6;
            animatedPosition.x += sin(phase) * 0.025;
            animatedPosition.y += cos(phase * 0.73) * 0.025;
            float4 worldPosition = mul(
                float4(animatedPosition, 1.0),
                u_worldTransforms[input.InstanceId]);
            output.Position = mul(worldPosition, u_viewProjection);
#if defined(TELOS_TEST_UNIFORM_ALLOCATOR_STRESS)
            output.Position.x += u_padding[1023].x * 0.000001;
#endif
            output.WorldPosition = worldPosition.xyz;
            output.WorldNormal = normalize(mul(
                float4(input.Normal, 0.0),
                u_worldTransforms[input.InstanceId]).xyz);
            output.UV0 = input.UV0;
            output.UV1 = input.UV1;
            output.Color = input.Color;
            output.VertexLookup = u_baseColorTexture.SampleLevel(u_baseColorSampler, input.UV0, 0.0);
            return output;
        }
    )";

    constexpr const char* TestFragmentShader = R"(
        // ViewParameters is uploaded once per view and shared by all draws.
        cbuffer ViewParameters
        {
            float4x4 u_viewProjection;
            float u_time;
            float3 u_animationPadding;
        };

        Texture2D<float4> u_baseColorTexture;
        SamplerState u_baseColorSampler;

        struct PixelInput
        {
            float4 Position : SV_Position;
            float3 WorldPosition : TEXCOORD1;
            float3 WorldNormal : TEXCOORD2;
            float2 UV1 : TEXCOORD3;
            float2 UV0 : TEXCOORD0;
            float4 Color : COLOR0;
            float4 VertexLookup : COLOR1;
        };

        float Hash21(float2 Point)
        {
            Point = frac(Point * float2(123.34, 456.21));
            Point += dot(Point, Point + 45.32);
            return frac(Point.x * Point.y);
        }

        float ValueNoise(float2 Point)
        {
            float2 Cell = floor(Point);
            float2 Local = frac(Point);
            Local = Local * Local * (3.0 - 2.0 * Local);

            float A = Hash21(Cell);
            float B = Hash21(Cell + float2(1.0, 0.0));
            float C = Hash21(Cell + float2(0.0, 1.0));
            float D = Hash21(Cell + float2(1.0, 1.0));
            return lerp(lerp(A, B, Local.x), lerp(C, D, Local.x), Local.y);
        }

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            float2 FlowUV = input.UV1 * float2(7.0, 5.0)
                + float2(u_time * 0.17, -u_time * 0.11);
            float Noise = ValueNoise(FlowUV * 2.0) * 0.55
                + ValueNoise(FlowUV * 4.0) * 0.30
                + ValueNoise(FlowUV * 8.0) * 0.15;

            float Radius = length((input.UV1 - 0.5) * float2(1.2, 1.0));
            float Rings = 0.5 + 0.5 * sin(
                Radius * 38.0 - u_time * 3.0 + Noise * 5.0);
            float Field = saturate(Noise * 0.58 + Rings * 0.42);

            float3 Palette = 0.5 + 0.5 * cos(
                6.28318 * (Field + float3(0.0, 0.33, 0.67) + u_time * 0.035));

            float4 Albedo = u_baseColorTexture.Sample(u_baseColorSampler, input.UV0);
            float3 Normal = normalize(input.WorldNormal);
            float3 LightDirection = normalize(float3(-0.85, 0.35, 0.45));
            float Diffuse = 0.22 + 0.78 * saturate(dot(Normal, LightDirection));
            float3 ViewDirection = normalize(-input.WorldPosition);
            float Fresnel = pow(1.0 - saturate(dot(Normal, ViewDirection)), 3.0);

            float3 Surface = Albedo.rgb * input.VertexLookup.rgb * input.Color.rgb;
            float3 Color = Surface * (0.30 + 0.48 * Diffuse)
                + Palette * (0.24 + 0.58 * Field)
                + Fresnel * float3(0.20, 0.70, 1.0);

            float Alpha = Albedo.a * (0.70 + 0.25 * (
                0.5 + 0.5 * sin(u_time * 1.1 + Radius * 16.0)));
            return float4(saturate(Color), Alpha);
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

    FTransform3f MakeStressWorldTransform(uint32_t Index)
    {
        constexpr uint32_t GridWidth = 128;
        constexpr float GridSpacing = 0.03f;
        constexpr float GridScale = 0.018f;

        const uint32_t Column = Index % GridWidth;
        const uint32_t Row = Index / GridWidth;

        FTransform3f Transform;
        Transform.Translation = FVector3f(
            5.0f,
            (static_cast<float>(Column) - 63.5f) * GridSpacing,
            (static_cast<float>(Row) - 63.5f) * GridSpacing);
        Transform.Rotation = FRotator3f(90.0f, 0.0f, 0.0f);
        Transform.Scale = FVector3f(GridScale, GridScale, GridScale);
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

    FShaderProgramSourceDesc MakeGraphicsProgramSource(bool bUniformAllocatorStress)
    {
        FShaderProgramSourceDesc Desc;
        Desc.VertexSource = TestVertexShader;
        Desc.FragmentSource = TestFragmentShader;
        Desc.VertexEntryPoint = "VSMain";
        Desc.FragmentEntryPoint = "PSMain";
        Desc.DebugName = "RenderTestSharedGraphicsProgram";
        Desc.bKeepIntermediate = true;
        if (bUniformAllocatorStress)
            Desc.Definitions.Add("TELOS_TEST_UNIFORM_ALLOCATOR_STRESS=1");
        return Desc;
    }

    // =========================================================================
    // Visual test fixtures
    // =========================================================================

    struct FVisualSolidVertex
    {
        float Position[3];
    };

    struct FVisualColorVertex
    {
        float Position[3];
        uint8_t Color[4];
    };

    struct FVisualMaterialVertex
    {
        float Position[3];
        float Normal[3];
        float UV0[2];
        float UV1[2];
        uint8_t Color[4];
    };

    struct FVisualTestImage
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t RowPitch = 0;
        std::vector<uint8_t> Pixels;
    };

    constexpr const char* VisualSolidVertexShader = R"(
        cbuffer SolidParams
        {
            float4 u_color;
            float4 u_rect;
            float4 u_depth;
        };

        struct VertexInput
        {
            float3 Position : POSITION;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(
                input.Position.xy * u_rect.zw + u_rect.xy,
                u_depth.x,
                1.0);
            return output;
        }
    )";

    constexpr const char* VisualSolidFragmentShader = R"(
        cbuffer SolidParams
        {
            float4 u_color;
            float4 u_rect;
            float4 u_depth;
        };

        struct PixelInput
        {
            float4 Position : SV_Position;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            return u_color;
        }
    )";

    constexpr const char* VisualVertexColorVertexShader = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float4 Color : COLOR0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.Color = input.Color;
            return output;
        }
    )";

    constexpr const char* VisualVertexColorFragmentShader = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            return input.Color;
        }
    )";

    // Diagnostic shader for the real stress-test vertex buffer. Its stride is
    // FRenderTestVertex (44 bytes), with COLOR0 stored at byte offset 40.
    // Bypassing the procedural material isolates vertex fetch and interpolation.
    constexpr const char* StressVertexColorVertexShader = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.Color = input.Color;
            return output;
        }
    )";

    constexpr const char* StressVertexColorFragmentShader = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            return input.Color;
        }
    )";

    constexpr const char* VisualMaterialVertexShader = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.Normal = input.Normal;
            output.UV0 = input.UV0;
            output.UV1 = input.UV1;
            output.Color = input.Color;
            return output;
        }
    )";

    constexpr const char* VisualMaterialFragmentShader = R"(
        Texture2D<float4> u_albedoTexture;
        SamplerState u_albedoSampler;
        Texture2D<float4> u_patternTexture;
        SamplerState u_patternSampler;

        cbuffer MaterialParams
        {
            float4 u_tint;
        };

        struct PixelInput
        {
            float4 Position : SV_Position;
            float3 Normal : NORMAL;
            float2 UV0 : TEXCOORD0;
            float2 UV1 : TEXCOORD1;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            float4 albedo = u_albedoTexture.Sample(u_albedoSampler, input.UV0);
            float4 pattern = u_patternTexture.Sample(u_patternSampler, input.UV1);
            float3 normal = normalize(input.Normal);
            float shade = 0.5 + 0.5 * normal.z;
            float4 result;
            result.rgb = albedo.rgb * pattern.rgb * input.Color.rgb * u_tint.rgb * shade;
            result.a = 1.0;
            return result;
        }
    )";

    constexpr const char* VisualCrossStageVertexShader = R"(
        Texture2D<float4> u_vertexTexture : register(t0);
        SamplerState u_vertexSampler : register(s0);

        struct VertexInput
        {
            float3 Position : POSITION;
            float2 UV : TEXCOORD0;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float2 UV : TEXCOORD0;
            float4 Tint : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput input)
        {
            VertexOutput output;
            output.Position = float4(input.Position, 1.0);
            output.UV = input.UV;
            output.Tint = u_vertexTexture.SampleLevel(u_vertexSampler, input.UV, 0.0);
            return output;
        }
    )";

    constexpr const char* VisualCrossStageFragmentShader = R"(
        Texture2D<float4> u_fragmentTexture : register(t1);
        SamplerState u_fragmentSampler : register(s1);

        struct PixelInput
        {
            float4 Position : SV_Position;
            float2 UV : TEXCOORD0;
            float4 Tint : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput input) : SV_Target0
        {
            float4 baseColor = u_fragmentTexture.Sample(u_fragmentSampler, input.UV);
            return float4(baseColor.rgb * input.Tint.rgb, 1.0);
        }
    )";

    constexpr const char* VisualComputeBufferShader = R"(
        cbuffer ComputeParams
        {
            float4 u_bias;
        };

        RWStructuredBuffer<float4> u_input;
        RWStructuredBuffer<float4> u_output;

        [shader("compute")]
        [numthreads(64, 1, 1)]
        void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
        {
            uint index = dispatchThreadId.x;
            float4 value = u_input[index];
            u_output[index] = float4(
                value.x * 2.0 + u_bias.x,
                value.y * 2.0 + u_bias.y,
                value.z * 2.0 + u_bias.z,
                1.0);
        }
    )";

    constexpr const char* VisualComputeReadOnlyShader = R"(
        StructuredBuffer<float4> u_readOnlyInput;
        RWStructuredBuffer<float4> u_writeOnlyOutput;

        [shader("compute")]
        [numthreads(64, 1, 1)]
        void CSMain(uint3 dispatchThreadId : SV_DispatchThreadID)
        {
            uint index = dispatchThreadId.x;
            float4 value = u_readOnlyInput[index];
            u_writeOnlyOutput[index] = float4(
                value.x + 1.0,
                value.y + 2.0,
                value.z + 3.0,
                1.0);
        }
    )";

    bool CreateVisualGraphicsProgram(
        IShaderProgramFactory& Factory,
        FRenderDevice& Device,
        const char* VertexSource,
        const char* FragmentSource,
        const char* DebugName,
        FShaderProgram& OutProgram)
    {
        FShaderProgramSourceDesc Source;
        Source.VertexSource = VertexSource;
        Source.FragmentSource = FragmentSource;
        Source.VertexEntryPoint = "VSMain";
        Source.FragmentEntryPoint = "PSMain";
        Source.DebugName = DebugName;
        Source.bKeepIntermediate = true;
        return Factory.CreateProgram(Device, Source, OutProgram) && OutProgram.IsValid();
    }

    bool CreateVisualComputeProgram(
        IShaderProgramFactory& Factory,
        FRenderDevice& Device,
        const char* ComputeSource,
        const char* DebugName,
        FShaderProgram& OutProgram)
    {
        FShaderProgramSourceDesc Source;
        Source.ComputeSource = ComputeSource;
        Source.ComputeEntryPoint = "CSMain";
        Source.DebugName = DebugName;
        Source.bKeepIntermediate = true;
        return Factory.CreateProgram(Device, Source, OutProgram) && OutProgram.IsValid();
    }

    bool MakeVisualUniform(const char* Name, FShaderUniform& OutUniform)
    {
        FShaderUniformDesc Desc;
        Desc.Name = Name;
        return OutUniform.Create(Desc);
    }

    bool GetVisualPixel(
        const FVisualTestImage& Image,
        uint32_t X, uint32_t Y,
        uint8_t OutRGBA[4])
    {
        if (X >= Image.Width || Y >= Image.Height
            || Image.Pixels.empty())
        {
            return false;
        }
        const size_t Offset = static_cast<size_t>(Y) * Image.RowPitch
            + static_cast<size_t>(X) * 4u;
        if (Offset + 4 > Image.Pixels.size())
            return false;
        std::memcpy(OutRGBA, Image.Pixels.data() + Offset, 4);
        return true;
    }

    bool CheckVisualPixel(
        const FVisualTestImage& Image,
        const char* TestName,
        const char* PointName,
        uint32_t X, uint32_t Y,
        uint8_t ExpectedR, uint8_t ExpectedG, uint8_t ExpectedB,
        int Tolerance)
    {
        uint8_t Pixel[4] = {0, 0, 0, 0};
        if (!GetVisualPixel(Image, X, Y, Pixel))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] {} failed: probe '{}' ({},{}) is outside the readback image.",
                TestName, PointName, X, Y);
            return false;
        }

        const int DiffR = std::abs(static_cast<int>(Pixel[0]) - static_cast<int>(ExpectedR));
        const int DiffG = std::abs(static_cast<int>(Pixel[1]) - static_cast<int>(ExpectedG));
        const int DiffB = std::abs(static_cast<int>(Pixel[2]) - static_cast<int>(ExpectedB));
        if (DiffR <= Tolerance && DiffG <= Tolerance && DiffB <= Tolerance)
            return true;

        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] {} failed at '{}' ({},{}): got RGB=({},{},{}), expected ~({},{},{}) tol={}.",
            TestName, PointName, X, Y,
            Pixel[0], Pixel[1], Pixel[2],
            ExpectedR, ExpectedG, ExpectedB, Tolerance);
        return false;
    }

    bool ReadbackVisualTarget(
        IRHIDevice& RHI,
        FRenderDevice& Device,
        FTexture& ColorTexture,
        uint32_t Width,
        uint32_t Height,
        FVisualTestImage& OutImage)
    {
        IRHITexture* SourceTexture = ColorTexture.GetRHITexture();
        IRHICommandQueue* CopyQueue = RHI.GetCommandQueue(ERHICommandQueueType::Copy);
        if (!SourceTexture || !CopyQueue)
            return false;

        constexpr uint32_t BytesPerPixel = 4;
        const uint32_t RowAlignment = std::max(
            1u, RHI.GetCapabilities().TextureTransferRowPitchAlignment);
        const uint64_t MinimumRowPitch = static_cast<uint64_t>(Width) * BytesPerPixel;
        const uint64_t RowPitch =
            ((MinimumRowPitch + RowAlignment - 1) / RowAlignment) * RowAlignment;
        const uint32_t SliceAlignment = std::max(
            1u, RHI.GetCapabilities().TextureTransferSlicePitchAlignment);
        const uint64_t MinimumSlicePitch = RowPitch * Height;
        const uint64_t SlicePitch =
            ((MinimumSlicePitch + SliceAlignment - 1) / SliceAlignment) * SliceAlignment;
        if (RowPitch > UINT32_MAX || SlicePitch > UINT32_MAX)
            return false;

        FRHITextureDataLayout Layout;
        Layout.RowPitch = static_cast<uint32_t>(RowPitch);
        Layout.SlicePitch = static_cast<uint32_t>(SlicePitch);

        FRHITextureRegion Region;
        Region.Width = Width;
        Region.Height = Height;
        Region.Depth = 1;

        FRHIBufferCreateDesc BufferDesc;
        BufferDesc.Size = SlicePitch;
        BufferDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
        BufferDesc.bHostReadable = true;
        BufferDesc.DebugName = "RenderTestVisualReadback";

        TUniquePtr<IRHIBuffer> ReadbackBuffer = RHI.CreateBuffer(BufferDesc);
        TUniquePtr<IRHICommandAllocator> Allocator =
            RHI.CreateCommandAllocator(ERHICommandQueueType::Copy);
        if (!ReadbackBuffer.IsValid() || !Allocator.IsValid())
            return false;

        TUniquePtr<IRHICommandList> CommandList =
            RHI.CreateCommandList(ERHICommandQueueType::Copy, *Allocator);
        TUniquePtr<IRHIFence> Fence = RHI.CreateFence();
        if (!CommandList.IsValid() || !Fence.IsValid() || !CommandList->Begin())
            return false;

        FRHIResourceBarrierDesc ToCopySource;
        ToCopySource.Resource = SourceTexture;
        ToCopySource.Before = ERHIResourceState::ShaderResource;
        ToCopySource.After = ERHIResourceState::CopySource;

        FRHIResourceBarrierDesc BackToShaderResource;
        BackToShaderResource.Resource = SourceTexture;
        BackToShaderResource.Before = ERHIResourceState::CopySource;
        BackToShaderResource.After = ERHIResourceState::ShaderResource;

        if (!CommandList->ResourceBarrier(&ToCopySource, 1)
            || !CommandList->CopyTextureToBuffer(
                *ReadbackBuffer, Layout, *SourceTexture, Region)
            || !CommandList->ResourceBarrier(&BackToShaderResource, 1)
            || !CommandList->End())
        {
            return false;
        }

        FRHIQueueSubmitDesc SubmitDesc;
        SubmitDesc.CommandLists.Add(CommandList.Get());

        IRHIFence* GraphicsFence = Device.GetGraphicsRetirementFence();
        const uint64_t GraphicsValue = Device.GetLastGraphicsRetirementValue();
        if (GraphicsFence && GraphicsValue)
        {
            FRHIQueueFencePoint GraphicsWait;
            GraphicsWait.Fence = GraphicsFence;
            GraphicsWait.Value = GraphicsValue;
            SubmitDesc.Waits.Add(GraphicsWait);
        }
        else
        {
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

        OutImage.Width = Width;
        OutImage.Height = Height;
        OutImage.RowPitch = static_cast<uint32_t>(RowPitch);
        OutImage.Pixels.resize(static_cast<size_t>(SlicePitch));
        return ReadbackBuffer->Readback(0, OutImage.Pixels.data(), SlicePitch);
    }

    constexpr std::array<FVisualSolidVertex, 6> MakeVisualFullscreenQuad()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}},
            {{ 1.0f,  1.0f, 0.0f}},
            {{ 1.0f,  1.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}},
            {{ 1.0f, -1.0f, 0.0f}}
        }};
    }

    constexpr std::array<FVisualColorVertex, 6> MakeVisualColorQuad()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}, {255, 0, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 255, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 255, 0, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 255, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 255, 255}},
            {{ 1.0f, -1.0f, 0.0f}, {255, 255, 255, 255}}
        }};
    }

    constexpr std::array<FVisualMaterialVertex, 6> MakeVisualMaterialQuad()
    {
        auto Vertex = [](float X, float Y, float U, float V) -> FVisualMaterialVertex
        {
            FVisualMaterialVertex Result{};
            Result.Position[0] = X;
            Result.Position[1] = Y;
            Result.Position[2] = 0.0f;
            Result.Normal[0] = 1.0f;
            Result.Normal[1] = 0.0f;
            Result.Normal[2] = 0.0f;
            Result.UV0[0] = U;
            Result.UV0[1] = V;
            Result.UV1[0] = U;
            Result.UV1[1] = V;
            Result.Color[0] = 128;
            Result.Color[1] = 128;
            Result.Color[2] = 128;
            Result.Color[3] = 255;
            return Result;
        };
        return {{
            Vertex(-1.0f,  1.0f, 0.0f, 0.0f),
            Vertex(-1.0f, -1.0f, 0.0f, 1.0f),
            Vertex( 1.0f,  1.0f, 1.0f, 0.0f),
            Vertex( 1.0f,  1.0f, 1.0f, 0.0f),
            Vertex(-1.0f, -1.0f, 0.0f, 1.0f),
            Vertex( 1.0f, -1.0f, 1.0f, 1.0f)
        }};
    }

    constexpr std::array<FVisualColorVertex, 6> MakeVisualCrossStageQuad()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}, {0, 0, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 0, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 0, 0, 255}},
            {{ 1.0f,  1.0f, 0.0f}, {0, 0, 0, 255}},
            {{-1.0f, -1.0f, 0.0f}, {0, 0, 0, 255}},
            {{ 1.0f, -1.0f, 0.0f}, {0, 0, 0, 255}}
        }};
    }

    // Shared vertex layout helper for the cross-stage quad: Position + UV.
    struct FVisualCrossStageVertex
    {
        float Position[3];
        float UV[2];
    };

    constexpr std::array<FVisualCrossStageVertex, 6> MakeVisualCrossStageVertices()
    {
        return {{
            {{-1.0f,  1.0f, 0.0f}, {0.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
            {{ 1.0f,  1.0f, 0.0f}, {1.0f, 0.0f}},
            {{ 1.0f,  1.0f, 0.0f}, {1.0f, 0.0f}},
            {{-1.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
            {{ 1.0f, -1.0f, 0.0f}, {1.0f, 1.0f}}
        }};
    }

    constexpr std::array<FVisualSolidVertex, 6> MakeVisualWindingTriangles()
    {
        // Left triangle is counter-clockwise in NDC (positive signed area with
        // +Y up). Right triangle uses the opposite winding for culling checks.
        return {{
            {{-0.9f,  0.9f, 0.0f}},
            {{-0.9f, -0.9f, 0.0f}},
            {{-0.1f, -0.9f, 0.0f}},
            {{ 0.9f,  0.9f, 0.0f}},
            {{ 0.9f, -0.9f, 0.0f}},
            {{ 0.1f, -0.9f, 0.0f}}
        }};
    }

    constexpr uint32_t VisualTestTargetWidth = 256;
    constexpr uint32_t VisualTestTargetHeight = 256;

    bool CreateVisualVertexBuffer(
        FRenderDevice& Device,
        FVertexBuffer& OutBuffer,
        const char* DebugName,
        const void* Data,
        uint32_t DataSize,
        uint16_t Stride,
        std::initializer_list<FRenderVertexAttribute> Attributes)
    {
        FRenderVertexBufferDesc Desc;
        Desc.DebugName = DebugName;
        Desc.Size = DataSize;
        Desc.Layout.Stride = Stride;
        for (const FRenderVertexAttribute& Attribute : Attributes)
        {
            if (Desc.Layout.AttributeCount >= FRenderVertexLayout::MaxAttributes)
                return false;
            Desc.Layout.Attributes[Desc.Layout.AttributeCount++] = Attribute;
        }
        return OutBuffer.Create(Device, Desc, Data);
    }

    bool CreateVisualColorTexture(
        FRenderDevice& Device,
        FTexture& OutTexture,
        uint8_t R, uint8_t G, uint8_t B, uint8_t A)
    {
        FTextureDesc Desc;
        Desc.Width = 1;
        Desc.Height = 1;
        Desc.Depth = 1;
        Desc.Format = EPixelFormat::RGBA8;
        if (!OutTexture.Create(Device, Desc))
            return false;
        const std::array<uint8_t, 4> Texel{{R, G, B, A}};
        return OutTexture.Update(0, 0, 0, 1, 1, Texel.data(),
            static_cast<uint32_t>(Texel.size()));
    }

    struct FVisualTestRunner
    {
        FRenderDevice& Device;
        IShaderProgramFactory& Factory;
        IRHIDevice& RHI;
        FRenderTargetResource Target;

        FShaderProgram SolidProgram;
        FShaderProgram VertexColorProgram;
        FShaderProgram MaterialProgram;
        FShaderProgram CrossStageProgram;

        FVertexBuffer FullscreenSolidVB;
        FVertexBuffer ColorQuadVB;
        FVertexBuffer MaterialQuadVB;
        FVertexBuffer CrossStageVB;

        FShaderUniform ColorUniform;
        FShaderUniform RectUniform;
        FShaderUniform DepthUniform;
        FShaderUniform TintUniform;
        FShaderUniform AlbedoSamplerUniform;
        FShaderUniform PatternSamplerUniform;
        FShaderUniform VertexSamplerUniform;
        FShaderUniform FragmentSamplerUniform;

        bool bSolidProgramValid = false;
        bool bVertexColorProgramValid = false;
        bool bMaterialProgramValid = false;
        bool bCrossStageProgramValid = false;
        bool bFullscreenSolidVBValid = false;
        bool bColorQuadVBValid = false;
        bool bMaterialQuadVBValid = false;
        bool bCrossStageVBValid = false;
        bool bSolidUniformsValid = false;
        bool bMaterialUniformsValid = false;
        bool bCrossStageUniformsValid = false;

        int32_t Passed = 0;
        int32_t Failed = 0;

        FVisualTestRunner(
            FRenderDevice& InDevice,
            IShaderProgramFactory& InFactory,
            IRHIDevice& InRHI)
            : Device(InDevice), Factory(InFactory), RHI(InRHI)
        {
        }

        bool Initialize()
        {
            FRenderTargetResourceDesc TargetDesc;
            TargetDesc.Width = VisualTestTargetWidth;
            TargetDesc.Height = VisualTestTargetHeight;
            TargetDesc.ColorFormat = EPixelFormat::RGBA8;
            if (!Target.Create(Device, TargetDesc))
            {
                TELOS_LOG(LogCore, Error,
                    "[RenderTest/Visual] Failed to create the {}x{} offscreen visual target.",
                    VisualTestTargetWidth, VisualTestTargetHeight);
                return false;
            }

            bSolidProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualSolidVertexShader, VisualSolidFragmentShader,
                "RenderTestVisualSolidProgram", SolidProgram);
            bVertexColorProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualVertexColorVertexShader, VisualVertexColorFragmentShader,
                "RenderTestVisualVertexColorProgram", VertexColorProgram);
            bMaterialProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualMaterialVertexShader, VisualMaterialFragmentShader,
                "RenderTestVisualMaterialProgram", MaterialProgram);
            bCrossStageProgramValid = CreateVisualGraphicsProgram(
                Factory, Device, VisualCrossStageVertexShader, VisualCrossStageFragmentShader,
                "RenderTestVisualCrossStageProgram", CrossStageProgram);

            if (!bSolidProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Solid fixture program creation failed.");
            if (!bVertexColorProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Vertex-color fixture program creation failed.");
            if (!bMaterialProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Material fixture program creation failed.");
            if (!bCrossStageProgramValid)
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Cross-stage fixture program creation failed.");

            constexpr auto FullscreenVertices = MakeVisualFullscreenQuad();
            bFullscreenSolidVBValid = CreateVisualVertexBuffer(
                Device, FullscreenSolidVB, "RenderTestVisualFullscreenSolidVB",
                FullscreenVertices.data(), static_cast<uint32_t>(sizeof(FullscreenVertices)),
                static_cast<uint16_t>(sizeof(FVisualSolidVertex)),
                {{
                    ERenderVertexElement::Position,
                    ERenderVertexFormat::Float3,
                    static_cast<uint16_t>(offsetof(FVisualSolidVertex, Position))
                }});

            constexpr auto ColorVertices = MakeVisualColorQuad();
            bColorQuadVBValid = CreateVisualVertexBuffer(
                Device, ColorQuadVB, "RenderTestVisualColorQuadVB",
                ColorVertices.data(), static_cast<uint32_t>(sizeof(ColorVertices)),
                static_cast<uint16_t>(sizeof(FVisualColorVertex)),
                {
                    { ERenderVertexElement::Position, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualColorVertex, Position)) },
                    { ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
                      static_cast<uint16_t>(offsetof(FVisualColorVertex, Color)) }
                });

            constexpr auto MaterialVertices = MakeVisualMaterialQuad();
            bMaterialQuadVBValid = CreateVisualVertexBuffer(
                Device, MaterialQuadVB, "RenderTestVisualMaterialQuadVB",
                MaterialVertices.data(), static_cast<uint32_t>(sizeof(MaterialVertices)),
                static_cast<uint16_t>(sizeof(FVisualMaterialVertex)),
                {
                    { ERenderVertexElement::Position, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, Position)) },
                    { ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, Normal)) },
                    { ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, UV0)) },
                    { ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, UV1)) },
                    { ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
                      static_cast<uint16_t>(offsetof(FVisualMaterialVertex, Color)) }
                });

            constexpr auto CrossStageVertices = MakeVisualCrossStageVertices();
            bCrossStageVBValid = CreateVisualVertexBuffer(
                Device, CrossStageVB, "RenderTestVisualCrossStageVB",
                CrossStageVertices.data(), static_cast<uint32_t>(sizeof(CrossStageVertices)),
                static_cast<uint16_t>(sizeof(FVisualCrossStageVertex)),
                {
                    { ERenderVertexElement::Position, ERenderVertexFormat::Float3,
                      static_cast<uint16_t>(offsetof(FVisualCrossStageVertex, Position)) },
                    { ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
                      static_cast<uint16_t>(offsetof(FVisualCrossStageVertex, UV)) }
                });

            if (!bFullscreenSolidVBValid || !bColorQuadVBValid
                || !bMaterialQuadVBValid || !bCrossStageVBValid)
            {
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Failed to create one or more visual test vertex buffers.");
            }

            bSolidUniformsValid = MakeVisualUniform("u_color", ColorUniform)
                && MakeVisualUniform("u_rect", RectUniform)
                && MakeVisualUniform("u_depth", DepthUniform);
            bMaterialUniformsValid = MakeVisualUniform("u_tint", TintUniform)
                && MakeVisualUniform("u_albedoSampler", AlbedoSamplerUniform)
                && MakeVisualUniform("u_patternSampler", PatternSamplerUniform);
            bCrossStageUniformsValid = MakeVisualUniform("u_vertexSampler", VertexSamplerUniform)
                && MakeVisualUniform("u_fragmentSampler", FragmentSamplerUniform);
            if (!bSolidUniformsValid || !bMaterialUniformsValid || !bCrossStageUniformsValid)
            {
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] Failed to create one or more visual test uniform bindings.");
                return false;
            }
            return true;
        }

        bool Readback(FVisualTestImage& OutImage)
        {
            FTexture* ColorTexture = Target.GetColorTexture();
            return ColorTexture
                && ReadbackVisualTarget(RHI, Device, *ColorTexture,
                    VisualTestTargetWidth, VisualTestTargetHeight, OutImage);
        }

        void Report(const char* TestName, bool bPassed)
        {
            if (bPassed)
            {
                ++Passed;
            }
            else
            {
                ++Failed;
                TELOS_LOG(LogCore, Error, "[RenderTest/Visual] {} failed.", TestName);
            }
        }
    };

    bool RunVisualVertexColorTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bVertexColorProgramValid || !Runner.bColorQuadVBValid)
            return false;

        FVisualTestImage Image;
        bool bOk = true;
        if (!Runner.Target.BeginFrame())
            return false;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;

        FRenderPipelineState State;
        State.CullMode = ERenderCullMode::None;
        State.bDepthTest = false;
        State.bDepthWrite = false;
        Pass->SetPipelineState(State);
        if (!Pass->BindVertexBuffer(Runner.ColorQuadVB)
            || !Pass->BindProgram(Runner.VertexColorProgram)
            || !Pass->Draw(6))
            bOk = false;
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;

        // Piecewise-linear color quad: red top-left, green top-right, blue
        // bottom-left, white bottom-right. The center lies on the diagonal
        // between blue and green, validating UNorm8x4 conversion and interpolation.
        if (!CheckVisualPixel(Image, "VertexColor", "top-left", 2, 2, 250, 2, 2, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "top-right", 253, 2, 0, 253, 2, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "bottom-left", 2, 253, 0, 2, 253, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "bottom-right", 253, 253, 250, 253, 253, 4)) bOk = false;
        if (!CheckVisualPixel(Image, "VertexColor", "center", 128, 128, 0, 128, 128, 4)) bOk = false;
        return bOk;
    }

    bool RunVisualStressVertexColorTest(
        FVisualTestRunner& Runner,
        const TSharedPtr<FVertexBuffer>& StressVertexBuffer,
        const TSharedPtr<FIndexBuffer>& StressIndexBuffer)
    {
        if (!StressVertexBuffer.IsValid() || !StressIndexBuffer.IsValid())
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Stress vertex-color diagnostic is missing its source buffers.");
            return false;
        }

        TSharedPtr<FShaderProgram> Program = MakeShared<FShaderProgram>();
        if (!CreateVisualGraphicsProgram(
                Runner.Factory, Runner.Device,
                StressVertexColorVertexShader, StressVertexColorFragmentShader,
                "RenderTestStressVertexColorPassthroughProgram", *Program))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Stress vertex-color passthrough program creation failed.");
            return false;
        }

        FVisualTestImage Image;
        if (!Runner.Target.BeginFrame())
            return false;

        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
        {
            Runner.Target.EndFrame();
            return false;
        }

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
        {
            Runner.Target.EndFrame();
            return false;
        }

        FRenderPipelineState State;
        State.CullMode = ERenderCullMode::None;
        State.bDepthTest = false;
        State.bDepthWrite = false;
        State.bBlendEnabled = false;
        Pass->SetPipelineState(State);

        // Draw the first indexed triangle from the exact vertex and index
        // buffers used by the 16,384-primitive scene. This preserves the real
        // 44-byte vertex stride and COLOR0 byte offset instead of testing a
        // smaller synthetic vertex structure.
        const bool bDrawSucceeded =
            Pass->BindVertexBuffer(StressVertexBuffer)
            && Pass->BindIndexBuffer(StressIndexBuffer)
            && Pass->BindProgram(Program)
            && Pass->DrawIndexed(3, 0);
        const bool bPassEnded = Pass->End();
        const bool bFrameEnded = Runner.Target.EndFrame();
        if (!bDrawSucceeded || !bPassEnded || !bFrameEnded || !Runner.Readback(Image))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Stress vertex-color passthrough draw/readback failed.");
            return false;
        }

        uint32_t ColoredPixels = 0;
        uint32_t RedDominantPixels = 0;
        uint32_t GreenDominantPixels = 0;
        uint32_t BlueDominantPixels = 0;
        uint8_t MinRGB[3] = {255, 255, 255};
        uint8_t MaxRGB[3] = {0, 0, 0};

        for (uint32_t Y = 0; Y < Image.Height; ++Y)
        {
            for (uint32_t X = 0; X < Image.Width; ++X)
            {
                uint8_t Pixel[4] = {};
                if (!GetVisualPixel(Image, X, Y, Pixel))
                    return false;
                if (std::max({Pixel[0], Pixel[1], Pixel[2]}) <= 8)
                    continue;

                ++ColoredPixels;
                for (uint32_t Channel = 0; Channel < 3; ++Channel)
                {
                    MinRGB[Channel] = std::min(MinRGB[Channel], Pixel[Channel]);
                    MaxRGB[Channel] = std::max(MaxRGB[Channel], Pixel[Channel]);
                }

                if (static_cast<uint32_t>(Pixel[0]) > static_cast<uint32_t>(Pixel[1]) + 16
                    && static_cast<uint32_t>(Pixel[0]) > static_cast<uint32_t>(Pixel[2]) + 16)
                {
                    ++RedDominantPixels;
                }
                if (static_cast<uint32_t>(Pixel[1]) > static_cast<uint32_t>(Pixel[0]) + 16
                    && static_cast<uint32_t>(Pixel[1]) > static_cast<uint32_t>(Pixel[2]) + 16)
                {
                    ++GreenDominantPixels;
                }
                if (static_cast<uint32_t>(Pixel[2]) > static_cast<uint32_t>(Pixel[0]) + 16
                    && static_cast<uint32_t>(Pixel[2]) > static_cast<uint32_t>(Pixel[1]) + 16)
                {
                    ++BlueDominantPixels;
                }
            }
        }

        const bool bPassed = ColoredPixels >= 1000
            && RedDominantPixels >= 25
            && GreenDominantPixels >= 25
            && BlueDominantPixels >= 25;
        if (!bPassed)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] StressVertexColorPassthrough failed: pixels={}, "
                "RGB range R={}..{}, G={}..{}, B={}..{}, dominant pixels R={} G={} B={}.",
                ColoredPixels,
                MinRGB[0], MaxRGB[0], MinRGB[1], MaxRGB[1], MinRGB[2], MaxRGB[2],
                RedDominantPixels, GreenDominantPixels, BlueDominantPixels);
        }

        return bPassed;
    }

    bool RunVisualDepthTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bFullscreenSolidVBValid
            || !Runner.bSolidUniformsValid)
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> Red{{1.0f, 0.0f, 0.0f, 1.0f}};
        const std::array<float, 4> Green{{0.0f, 1.0f, 0.0f, 1.0f}};
        const std::array<float, 4> Blue{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> Yellow{{1.0f, 1.0f, 0.0f, 1.0f}};
        const std::array<float, 4> DepthNear{{0.25f, 0.0f, 0.0f, 0.0f}};
        const std::array<float, 4> DepthMid{{0.50f, 0.0f, 0.0f, 0.0f}};
        const std::array<float, 4> DepthMidUpper{{0.55f, 0.0f, 0.0f, 0.0f}};
        const std::array<float, 4> DepthFar{{0.75f, 0.0f, 0.0f, 0.0f}};

        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass || !Runner.Target.BeginFrame())
            return false;

        // Scene A: LessEqual depth ordering with depth writes.
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = true;
            State.bDepthWrite = true;
            State.DepthCompare = ERenderDepthCompare::LessEqual;
            Pass->SetPipelineState(State);

            const auto DrawSolid = [&](const std::array<float, 4>& Color,
                                       const std::array<float, 4>& Depth) -> bool
            {
                return Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                    && Pass->BindProgram(Runner.SolidProgram)
                    && Pass->SetUniform(Runner.ColorUniform, Color.data(), 1)
                    && Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                    && Pass->SetUniform(Runner.DepthUniform, Depth.data(), 1)
                    && Pass->Draw(6);
            };

            if (!DrawSolid(Red, DepthFar)) bOk = false;
            if (!DrawSolid(Green, DepthNear)) bOk = false;
            if (!DrawSolid(Blue, DepthMid)) bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "DepthOrder", "center", 128, 128, 0, 255, 0, 2))
            bOk = false;

        // Scene B1: Greater compare rejects the nearer fragment.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = true;
            State.bDepthWrite = true;
            State.DepthCompare = ERenderDepthCompare::LessEqual;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            State.bDepthTest = true;
            State.bDepthWrite = false;
            State.DepthCompare = ERenderDepthCompare::Greater;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Green.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthNear.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "DepthGreaterReject", "center", 128, 128, 255, 0, 0, 2))
            bOk = false;

        // Scene B2: Greater accepts farther fragments and depth writes stay off.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = true;
            State.bDepthWrite = true;
            State.DepthCompare = ERenderDepthCompare::LessEqual;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            State.bDepthTest = true;
            State.bDepthWrite = false;
            State.DepthCompare = ERenderDepthCompare::Greater;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Blue.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthFar.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Yellow.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMidUpper.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "DepthGreaterAcceptNoWrite", "center", 128, 128, 255, 255, 0, 2))
            bOk = false;
        return bOk;
    }

    bool RunVisualBlendTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bFullscreenSolidVBValid
            || !Runner.bSolidUniformsValid)
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> White{{1.0f, 1.0f, 1.0f, 1.0f}};
        const std::array<float, 4> RedHalf{{1.0f, 0.0f, 0.0f, 0.5f}};
        const std::array<float, 4> BlueHalf{{0.0f, 0.0f, 1.0f, 0.5f}};
        const std::array<float, 4> Source{{0.25f, 0.75f, 0.5f, 1.0f}};
        const std::array<float, 4> DepthMid{{0.5f, 0.0f, 0.0f, 0.0f}};

        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;

        // Write masks via explicit per-target blend state.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            FRenderBlendAttachmentState Blend;
            Blend.bEnabled = false;
            Blend.WriteMask = ERenderColorWriteMask::Red | ERenderColorWriteMask::Blue;
            State.ColorBlendStates.Add(Blend);
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, White.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "BlendWriteMask", "center", 128, 128, 255, 0, 255, 2))
            bOk = false;

        // Straight-alpha compositing across two draws.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            FRenderBlendAttachmentState Blend;
            Blend.bEnabled = true;
            Blend.SourceColor = ERenderBlendFactor::SourceAlpha;
            Blend.DestinationColor = ERenderBlendFactor::OneMinusSourceAlpha;
            Blend.ColorOperation = ERenderBlendOperation::Add;
            Blend.SourceAlpha = ERenderBlendFactor::One;
            Blend.DestinationAlpha = ERenderBlendFactor::OneMinusSourceAlpha;
            Blend.AlphaOperation = ERenderBlendOperation::Add;
            Blend.WriteMask = ERenderColorWriteMask::All;
            State.ColorBlendStates.Add(Blend);
            Pass->SetPipelineState(State);

            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, RedHalf.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;

            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, BlueHalf.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "BlendAlpha", "center", 128, 128, 64, 0, 128, 4))
            bOk = false;

        struct FBlendOpCase
        {
            const char* Name;
            ERenderBlendOperation Operation;
            uint8_t R;
            uint8_t G;
            uint8_t B;
        };
        const FBlendOpCase OpCases[] = {
            { "Subtract", ERenderBlendOperation::Subtract, 0, 64, 0 },
            { "ReverseSubtract", ERenderBlendOperation::ReverseSubtract, 64, 0, 0 },
            { "Minimum", ERenderBlendOperation::Minimum, 64, 128, 128 },
            { "Maximum", ERenderBlendOperation::Maximum, 128, 191, 128 }
        };
        for (const FBlendOpCase& Case : OpCases)
        {
            if (!Runner.Target.BeginFrame())
                return false;
            Pass->SetClearColor(FLinearColor(0.5f, 0.5f, 0.5f, 1.0f));
            if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
                return false;
            {
                FRenderPipelineState State;
                State.CullMode = ERenderCullMode::None;
                State.bDepthTest = false;
                State.bDepthWrite = false;
                FRenderBlendAttachmentState Blend;
                Blend.bEnabled = true;
                Blend.SourceColor = ERenderBlendFactor::One;
                Blend.DestinationColor = ERenderBlendFactor::One;
                Blend.ColorOperation = Case.Operation;
                Blend.SourceAlpha = ERenderBlendFactor::One;
                Blend.DestinationAlpha = ERenderBlendFactor::Zero;
                Blend.AlphaOperation = ERenderBlendOperation::Add;
                Blend.WriteMask = ERenderColorWriteMask::All;
                State.ColorBlendStates.Add(Blend);
                Pass->SetPipelineState(State);
                if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                    || !Pass->BindProgram(Runner.SolidProgram)
                    || !Pass->SetUniform(Runner.ColorUniform, Source.data(), 1)
                    || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                    || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                    || !Pass->Draw(6))
                    bOk = false;
            }
            if (!Pass->End() || !Runner.Target.EndFrame())
                bOk = false;
            if (!bOk || !Runner.Readback(Image))
                return false;
            if (!CheckVisualPixel(Image, "BlendOp", Case.Name, 128, 128,
                    Case.R, Case.G, Case.B, 3))
                bOk = false;
        }
        return bOk;
    }

    bool RunVisualCullTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bSolidUniformsValid)
            return false;

        constexpr auto Vertices = MakeVisualWindingTriangles();
        FVertexBuffer TriangleVB;
        if (!CreateVisualVertexBuffer(
                Runner.Device, TriangleVB, "RenderTestVisualWindingTrianglesVB",
                Vertices.data(), static_cast<uint32_t>(sizeof(Vertices)),
                static_cast<uint16_t>(sizeof(FVisualSolidVertex)),
                {{
                    ERenderVertexElement::Position,
                    ERenderVertexFormat::Float3,
                    static_cast<uint16_t>(offsetof(FVisualSolidVertex, Position))
                }}))
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> Red{{1.0f, 0.0f, 0.0f, 1.0f}};
        const std::array<float, 4> DepthMid{{0.5f, 0.0f, 0.0f, 0.0f}};

        struct FCullCase
        {
            const char* Name;
            ERenderCullMode CullMode;
            ERenderFrontFace FrontFace;
            bool bLeftVisible;
            bool bRightVisible;
        };
        const FCullCase Cases[] = {
            { "NoCull", ERenderCullMode::None,
              ERenderFrontFace::CounterClockwise, true, true },
            { "CullCCW", ERenderCullMode::CounterClockwise,
              ERenderFrontFace::CounterClockwise, false, true },
            { "CullCW", ERenderCullMode::Clockwise,
              ERenderFrontFace::CounterClockwise, true, false },
            { "CullCWFrontCW", ERenderCullMode::Clockwise,
              ERenderFrontFace::Clockwise, true, false }
        };

        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;
        bool bOk = true;
        FVisualTestImage Image;
        for (const FCullCase& Case : Cases)
        {
            if (!Runner.Target.BeginFrame())
                return false;
            Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
            if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
                return false;
            {
                FRenderPipelineState State;
                State.CullMode = Case.CullMode;
                State.FrontFace = Case.FrontFace;
                State.bDepthTest = false;
                State.bDepthWrite = false;
                Pass->SetPipelineState(State);
                if (!Pass->BindVertexBuffer(TriangleVB)
                    || !Pass->BindProgram(Runner.SolidProgram)
                    || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                    || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                    || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                    || !Pass->Draw(6))
                    bOk = false;
            }
            if (!Pass->End() || !Runner.Target.EndFrame())
                bOk = false;
            if (!bOk || !Runner.Readback(Image))
                return false;
            const uint8_t LeftR = Case.bLeftVisible ? 255 : 0;
            const uint8_t RightR = Case.bRightVisible ? 255 : 0;
            if (!CheckVisualPixel(Image, "Cull", Case.Name, 64, 192, LeftR, 0, 0, 2))
                bOk = false;
            if (!CheckVisualPixel(Image, "Cull", Case.Name, 192, 192, RightR, 0, 0, 2))
                bOk = false;
        }
        return bOk;
    }

    bool RunVisualMaterialTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bMaterialProgramValid || !Runner.bMaterialQuadVBValid
            || !Runner.bMaterialUniformsValid)
            return false;

        FTexture AlbedoTexture;
        FTexture PatternTexture;
        if (!CreateVisualColorTexture(Runner.Device, AlbedoTexture, 255, 255, 128, 255)
            || !CreateVisualColorTexture(Runner.Device, PatternTexture, 255, 128, 255, 255))
            return false;

        const std::array<float, 4> Tint{{1.0f, 0.5f, 1.0f, 1.0f}};
        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass || !Runner.Target.BeginFrame())
            return false;

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.MaterialQuadVB)
                || !Pass->BindProgram(Runner.MaterialProgram)
                || !Pass->SetUniform(Runner.TintUniform, Tint.data(), 1)
                || !Pass->BindTexture(0, Runner.AlbedoSamplerUniform, AlbedoTexture)
                || !Pass->BindTexture(0, Runner.PatternSamplerUniform, PatternTexture)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;

        // albedo * pattern * vertex color(0.5) * tint(1,0.5,1) * normal shade(0.5)
        if (!CheckVisualPixel(Image, "Material", "center", 128, 128, 64, 16, 32, 4))
            bOk = false;
        if (!CheckVisualPixel(Image, "Material", "top-left", 32, 32, 64, 16, 32, 4))
            bOk = false;
        if (!CheckVisualPixel(Image, "Material", "bottom-right", 224, 224, 64, 16, 32, 4))
            bOk = false;
        return bOk;
    }

    bool RunVisualCrossStageTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bCrossStageProgramValid || !Runner.bCrossStageVBValid
            || !Runner.bCrossStageUniformsValid)
            return false;

        FTexture VertexTexture;
        FTexture FragmentTexture;
        if (!CreateVisualColorTexture(Runner.Device, VertexTexture, 255, 128, 64, 255)
            || !CreateVisualColorTexture(Runner.Device, FragmentTexture, 128, 255, 128, 255))
            return false;

        bool bOk = true;
        FVisualTestImage Image;
        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass || !Runner.Target.BeginFrame())
            return false;

        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.CrossStageVB)
                || !Pass->BindProgram(Runner.CrossStageProgram)
                || !Pass->BindTexture(0, Runner.VertexSamplerUniform, VertexTexture)
                || !Pass->BindTexture(0, Runner.FragmentSamplerUniform, FragmentTexture)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;

        if (!CheckVisualPixel(Image, "CrossStageTexture", "center", 128, 128, 128, 128, 32, 3))
            bOk = false;
        if (!CheckVisualPixel(Image, "CrossStageTexture", "corner", 64, 64, 128, 128, 32, 3))
            bOk = false;
        return bOk;
    }

    bool RunVisualViewportAndLoadTest(FVisualTestRunner& Runner)
    {
        if (!Runner.bSolidProgramValid || !Runner.bFullscreenSolidVBValid
            || !Runner.bSolidUniformsValid)
            return false;

        const std::array<float, 4> FullRect{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> TopLeftRect{{-0.5f, 0.5f, 0.5f, 0.5f}};
        const std::array<float, 4> Red{{1.0f, 0.0f, 0.0f, 1.0f}};
        const std::array<float, 4> Blue{{0.0f, 0.0f, 1.0f, 1.0f}};
        const std::array<float, 4> DepthMid{{0.5f, 0.0f, 0.0f, 0.0f}};

        FRenderPass* Pass = Runner.Target.GetPrimaryPass();
        if (!Pass)
            return false;
        bool bOk = true;
        FVisualTestImage Image;

        // Viewport sub-rect placement and scissor clipping. Initialize the
        // whole target first so pixels outside the viewport are deterministic.
        if (!Runner.Target.BeginFrame())
            return false;
        const FIntRect SubRect(64, 64, 128, 128);
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true)
            || !Pass->End()
            || !Pass->Begin(Runner.Target, SubRect, false))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, FullRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "Viewport", "center", 128, 128, 255, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "left-outside", 32, 128, 0, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "right-outside", 224, 128, 0, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "top-outside", 128, 32, 0, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "Viewport", "bottom-outside", 128, 224, 0, 0, 0, 2))
            bOk = false;

        // Second pass with LoadOp Load must preserve the previous color.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true)
            || !Pass->End())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), false))
            return false;
        {
            FRenderPipelineState State;
            State.CullMode = ERenderCullMode::None;
            State.bDepthTest = false;
            State.bDepthWrite = false;
            Pass->SetPipelineState(State);
            if (!Pass->BindVertexBuffer(Runner.FullscreenSolidVB)
                || !Pass->BindProgram(Runner.SolidProgram)
                || !Pass->SetUniform(Runner.ColorUniform, Red.data(), 1)
                || !Pass->SetUniform(Runner.RectUniform, TopLeftRect.data(), 1)
                || !Pass->SetUniform(Runner.DepthUniform, DepthMid.data(), 1)
                || !Pass->Draw(6))
                bOk = false;
        }
        if (!Pass->End() || !Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "LoadPass", "drawn", 64, 64, 255, 0, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "LoadPass", "preserved-top-right", 192, 64, 0, 0, 255, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "LoadPass", "preserved-bottom-left", 64, 192, 0, 0, 255, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "LoadPass", "preserved-bottom-right", 192, 192, 0, 0, 255, 2))
            bOk = false;

        // A clear scoped to a viewport sub-rect must not clobber pixels outside it.
        if (!Runner.Target.BeginFrame())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, Runner.Target.GetRect(), true)
            || !Pass->End())
            return false;
        Pass->SetClearColor(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f));
        if (!Pass->Begin(Runner.Target, SubRect, true)
            || !Pass->End())
            return false;
        if (!Runner.Target.EndFrame())
            bOk = false;
        if (!bOk || !Runner.Readback(Image))
            return false;
        if (!CheckVisualPixel(Image, "SubrectClear", "cleared-inside", 128, 128, 0, 255, 0, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "SubrectClear", "preserved-outside", 32, 32, 0, 0, 255, 2))
            bOk = false;
        if (!CheckVisualPixel(Image, "SubrectClear", "preserved-far-corner", 224, 224, 0, 0, 255, 2))
            bOk = false;
        return bOk;
    }

    bool RunVisualComputeBuffersTest(FVisualTestRunner& Runner)
    {
        bool bComputeSupported = false;
        const FRHIDeviceCapabilities Caps = Runner.RHI.GetCapabilities();
        bComputeSupported = Caps.bComputeShaders;
        if (!bComputeSupported)
        {
            TELOS_LOG(LogCore, Warning,
                "[RenderTest/Visual] Compute shaders are unsupported; compute visual tests skipped.");
            return true;
        }

        FShaderProgram Program;
        if (!CreateVisualComputeProgram(
                Runner.Factory, Runner.Device, VisualComputeBufferShader,
                "RenderTestVisualComputeBuffersProgram", Program))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute multi-buffer fixture program creation failed.");
            return false;
        }

        constexpr uint32_t ElementCount = 64;
        constexpr uint32_t ElementSize = static_cast<uint32_t>(sizeof(float) * 4);
        constexpr uint32_t BufferSize = ElementCount * ElementSize;
        std::array<float, ElementCount * 4> InputValues{};
        for (uint32_t Index = 0; Index < ElementCount; ++Index)
        {
            InputValues[Index * 4 + 0] = static_cast<float>(Index);
            InputValues[Index * 4 + 1] = static_cast<float>(Index + 1);
            InputValues[Index * 4 + 2] = static_cast<float>(Index + 2);
            InputValues[Index * 4 + 3] = 0.0f;
        }

        FRHIStorageBufferDesc InputDesc;
        InputDesc.Size = BufferSize;
        InputDesc.DebugName = "RenderTestVisualComputeInput";
        FRHIStorageBufferDesc OutputDesc;
        OutputDesc.Size = BufferSize;
        OutputDesc.DebugName = "RenderTestVisualComputeOutput";

        FStorageBuffer InputBuffer;
        FStorageBuffer OutputBuffer;
        if (!InputBuffer.Create(Runner.Device, InputDesc, InputValues.data())
            || !OutputBuffer.Create(Runner.Device, OutputDesc))
            return false;

        FShaderUniform BiasUniform;
        if (!MakeVisualUniform("u_bias", BiasUniform))
            return false;
        const std::array<float, 4> Bias{{0.5f, 1.0f, -0.5f, 0.0f}};

        const FShaderProgramParameter* InputParameter = Program.FindParameter("u_input");
        const FShaderProgramParameter* OutputParameter = Program.FindParameter("u_output");
        if (!InputParameter || !OutputParameter)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute multi-buffer program is missing storage buffer reflection.");
            return false;
        }

        bool bDispatchOk = true;
        {
            FComputePass PassObject;
            if (!PassObject.Create(Runner.Device, "RenderTestVisualComputeBuffersPass")
                || !PassObject.Begin()
                || !PassObject.BindProgram(Program))
                bDispatchOk = false;
            if (bDispatchOk)
            {
                bDispatchOk = PassObject.SetUniform(BiasUniform, Bias.data(), 1)
                    && PassObject.BindStorageBuffer(
                        InputParameter->RegisterSpace, InputParameter->BindingIndex,
                        InputBuffer, ERHIAccess::Read)
                    && PassObject.BindStorageBuffer(
                        OutputParameter->RegisterSpace, OutputParameter->BindingIndex,
                        OutputBuffer, ERHIAccess::ReadWrite)
                    && PassObject.Dispatch(1, 1, 1)
                    && PassObject.End();
            }
            // Destroy waits for the dispatch fence before releasing the command
            // list and descriptor sets. Readback below must not race the GPU write.
            PassObject.Destroy();
        }
        if (!bDispatchOk)
            return false;

        std::array<float, ElementCount * 4> OutputValues{};
        if (!OutputBuffer.Readback(0, OutputValues.data(), BufferSize))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute output storage buffer readback failed.");
            return false;
        }

        const auto CheckElement = [&](uint32_t Index) -> bool
        {
            const float Expected[4] = {
                static_cast<float>(Index) * 2.0f + 0.5f,
                static_cast<float>(Index + 1) * 2.0f + 1.0f,
                static_cast<float>(Index + 2) * 2.0f - 0.5f,
                1.0f
            };
            for (uint32_t Channel = 0; Channel < 4; ++Channel)
            {
                if (std::abs(OutputValues[Index * 4 + Channel] - Expected[Channel]) > 1.0e-4f)
                {
                    TELOS_LOG(LogCore, Error,
                        "[RenderTest/Visual] ComputeBuffers mismatch at element {} channel {}: got {}, expected {}.",
                        Index, Channel, OutputValues[Index * 4 + Channel], Expected[Channel]);
                    return false;
                }
            }
            return true;
        };

        bool bOk = true;
        for (uint32_t Index : { 0u, 1u, 17u, 63u })
            if (!CheckElement(Index))
                bOk = false;
        return bOk;
    }

    bool RunVisualComputeReadOnlyBufferTest(FVisualTestRunner& Runner)
    {
        const FRHIDeviceCapabilities Caps = Runner.RHI.GetCapabilities();
        if (!Caps.bComputeShaders)
            return true;

        FShaderProgram Program;
        if (!CreateVisualComputeProgram(
                Runner.Factory, Runner.Device, VisualComputeReadOnlyShader,
                "RenderTestVisualComputeReadOnlyProgram", Program))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute read-only buffer fixture program creation failed.");
            return false;
        }

        constexpr uint32_t ElementCount = 64;
        constexpr uint32_t BufferSize = ElementCount * static_cast<uint32_t>(sizeof(float) * 4);
        std::array<float, ElementCount * 4> InputValues{};
        for (uint32_t Index = 0; Index < ElementCount; ++Index)
        {
            InputValues[Index * 4 + 0] = static_cast<float>(Index);
            InputValues[Index * 4 + 1] = static_cast<float>(Index + 10);
            InputValues[Index * 4 + 2] = static_cast<float>(Index + 20);
            InputValues[Index * 4 + 3] = 0.0f;
        }

        FRHIStorageBufferDesc InputDesc;
        InputDesc.Size = BufferSize;
        InputDesc.bHostVisible = true;
        InputDesc.DebugName = "RenderTestVisualReadOnlyInput";
        FRHIStorageBufferDesc OutputDesc;
        OutputDesc.Size = BufferSize;
        OutputDesc.bHostReadable = true;
        OutputDesc.DebugName = "RenderTestVisualReadOnlyOutput";

        FStorageBuffer InputBuffer;
        FStorageBuffer OutputBuffer;
        if (!InputBuffer.Create(Runner.Device, InputDesc, InputValues.data())
            || !OutputBuffer.Create(Runner.Device, OutputDesc))
            return false;

        const FShaderProgramParameter* InputParameter = Program.FindParameter("u_readOnlyInput");
        const FShaderProgramParameter* OutputParameter = Program.FindParameter("u_writeOnlyOutput");
        if (!InputParameter || !OutputParameter)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute read-only program is missing storage buffer reflection.");
            return false;
        }

        bool bDispatchOk = true;
        {
            FComputePass PassObject;
            if (!PassObject.Create(Runner.Device, "RenderTestVisualComputeReadOnlyPass")
                || !PassObject.Begin()
                || !PassObject.BindProgram(Program))
                bDispatchOk = false;
            if (bDispatchOk)
            {
                bDispatchOk = PassObject.BindStorageBuffer(
                        InputParameter->RegisterSpace, InputParameter->BindingIndex,
                        InputBuffer, ERHIAccess::Read)
                    && PassObject.BindStorageBuffer(
                        OutputParameter->RegisterSpace, OutputParameter->BindingIndex,
                        OutputBuffer, ERHIAccess::ReadWrite)
                    && PassObject.Dispatch(1, 1, 1)
                    && PassObject.End();
            }
            // Destroy waits for the dispatch fence before releasing the command
            // list and descriptor sets. Readback below must not race the GPU write.
            PassObject.Destroy();
        }
        if (!bDispatchOk)
            return false;

        std::array<float, ElementCount * 4> OutputValues{};
        if (!OutputBuffer.Readback(0, OutputValues.data(), BufferSize))
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Compute read-only output buffer readback failed.");
            return false;
        }

        bool bOk = true;
        for (uint32_t Index : { 0u, 5u, 63u })
        {
            const float Expected[4] = {
                static_cast<float>(Index) + 1.0f,
                static_cast<float>(Index + 10) + 2.0f,
                static_cast<float>(Index + 20) + 3.0f,
                1.0f
            };
            for (uint32_t Channel = 0; Channel < 4; ++Channel)
            {
                if (std::abs(OutputValues[Index * 4 + Channel] - Expected[Channel]) > 1.0e-4f)
                {
                    TELOS_LOG(LogCore, Error,
                        "[RenderTest/Visual] ComputeReadOnly mismatch at element {} channel {}: got {}, expected {}.",
                        Index, Channel, OutputValues[Index * 4 + Channel], Expected[Channel]);
                    bOk = false;
                }
            }
        }
        return bOk;
    }

    void RunVisualTestsOnRHI(
        FRenderDevice& Device,
        IShaderProgramFactory& Factory,
        IRHIDevice& RHI,
        const TSharedPtr<FVertexBuffer>& StressVertexBuffer,
        const TSharedPtr<FIndexBuffer>& StressIndexBuffer,
        int32_t& OutPassed,
        int32_t& OutFailed)
    {
        FVisualTestRunner Runner(Device, Factory, RHI);
        if (!Runner.Initialize())
        {
            OutPassed = 0;
            OutFailed = 1;
            TELOS_LOG(LogCore, Error,
                "[RenderTest/Visual] Visual test setup failed; no visual tests were executed.");
            return;
        }

        TELOS_LOG(LogCore, Info, "[TRACE] visual VertexColor begin");
        Runner.Report("VertexColor", RunVisualVertexColorTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual Stress begin");
        Runner.Report("StressVertexColorPassthrough",
            RunVisualStressVertexColorTest(Runner, StressVertexBuffer, StressIndexBuffer));
        TELOS_LOG(LogCore, Info, "[TRACE] visual Depth begin");
        Runner.Report("Depth", RunVisualDepthTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual Blend begin");
        Runner.Report("Blend", RunVisualBlendTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual Cull begin");
        Runner.Report("Cull", RunVisualCullTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual Material begin");
        Runner.Report("Material", RunVisualMaterialTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual CrossStage begin");
        Runner.Report("CrossStageTexture", RunVisualCrossStageTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual Viewport begin");
        Runner.Report("ViewportAndLoad", RunVisualViewportAndLoadTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual ComputeBuffers begin");
        Runner.Report("ComputeBuffers", RunVisualComputeBuffersTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual ComputeReadOnly begin");
        Runner.Report("ComputeReadOnlyBuffer", RunVisualComputeReadOnlyBufferTest(Runner));
        TELOS_LOG(LogCore, Info, "[TRACE] visual suite done");

        OutPassed = Runner.Passed;
        OutFailed = Runner.Failed;
    }
}

RRenderTestEngine::~RRenderTestEngine() = default;

bool RRenderTestEngine::RunVisualTests()
{
    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* Factory = GetShaderProgramFactory();
    if (!Device || !Device->IsInitialized() || !Factory)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] Visual suite requires an initialized render device and shader factory.");
        return false;
    }

    int32_t Passed = 0;
    int32_t Failed = 0;
    bool bRHICommandExecuted = false;

    const TSharedPtr<FVertexBuffer> StressVertexBuffer = TestVertexBuffer;
    const TSharedPtr<FIndexBuffer> StressIndexBuffer = TestIndexBuffer;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, Factory, StressVertexBuffer, StressIndexBuffer,
            &Passed, &Failed, &bRHICommandExecuted]()
        {
            bRHICommandExecuted = Device->ExecuteRHICommand(
                [Device, Factory, StressVertexBuffer, StressIndexBuffer,
                    &Passed, &Failed](IRHIDevice& RHI)
                {
                    RunVisualTestsOnRHI(
                        *Device, *Factory, RHI, StressVertexBuffer, StressIndexBuffer,
                        Passed, Failed);
                    return true;
                });
        });

    if (!bRenderThreadExecuted || !bRHICommandExecuted)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] Visual suite could not execute on the Render/RHI owner.");
        return false;
    }

    if (Failed > 0)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/Visual] Visual suite failed: {} of {} checks failed.",
            Failed, Passed + Failed);
    }
    return Passed > 0 && Failed == 0;
}

void RRenderTestEngine::Init()
{
    RDefaultEngine::Init();
    TELOS_LOG(LogCore, Info, "[TRACE] init: RDefaultEngine::Init done");

    RWorld* World = GetWorld();
    FRenderDevice* Device = GetRenderDevice();
    if (!World || !Device || !CreateRenderTestScene(*World, *Device))
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Failed to create the render-test reference scene.");
        RequestExit(1);
        return;
    }

    TELOS_LOG(LogCore, Info, "[TRACE] init: scene created");
    if (!InitializeRenderTests())
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Render test initialization failed.");
        RequestExit(1);
        return;
    }
    TELOS_LOG(LogCore, Info, "[TRACE] init: InitializeRenderTests done");

    // Visual assertions report failures but do not prevent the test scene from
    // remaining visible for inspection.
    TELOS_LOG(LogCore, Info, "[TRACE] init: RunVisualTests");
    RunVisualTests();
    TELOS_LOG(LogCore, Info, "[TRACE] init: RunVisualTests done");
    bRenderTestsInitialized = true;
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
    TELOS_LOG(LogCore, Info, "[TRACE] init: graphics resources + grid done");
    if (!InitializeComputeTest())
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Compute test setup/execution failed; graphics stress tests will continue.");
    TELOS_LOG(LogCore, Info, "[TRACE] init: compute test done");
    RunCopyQueueTest();
    TELOS_LOG(LogCore, Info, "[TRACE] init: copy queue test done");
    return true;
}

bool RRenderTestEngine::RunShaderValidationTests()
{
    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* Factory = GetShaderProgramFactory();
    if (!Device || !Factory)
        return false;

    constexpr const char* VertexSource = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput Input)
        {
            VertexOutput Output;
            Output.Position = float4(Input.Position, 1.0);
            Output.Color = float4(0.2, 0.7, 1.0, 1.0);
            return Output;
        }
    )";

    constexpr const char* MatchingFragmentSource = R"(
        struct PixelInput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput Input) : SV_Target0
        {
            return Input.Color + Input.Position * 0.00000001;
        }
    )";

    constexpr const char* MissingPositionFragmentSource = R"(
        struct PixelInput
        {
            float4 Color : COLOR0;
        };

        [shader("fragment")]
        float4 PSMain(PixelInput Input) : SV_Target0
        {
            return Input.Color;
        }
    )";

    const auto MakeSource = [VertexSource](const char* FragmentSource, const char* DebugName)
    {
        FShaderProgramSourceDesc Source;
        Source.VertexSource = VertexSource;
        Source.FragmentSource = FragmentSource;
        Source.VertexEntryPoint = "VSMain";
        Source.FragmentEntryPoint = "PSMain";
        Source.DebugName = DebugName;
        return Source;
    };

    FShaderProgram ValidProgram;
    const FShaderProgramSourceDesc ValidSource =
        MakeSource(MatchingFragmentSource, "RenderTestShaderValidationBaseline");
    if (!Factory->CreateProgram(*Device, ValidSource, ValidProgram)
        || !ValidProgram.IsValid())
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/ShaderValidation] Valid baseline shader program was rejected.");
        ValidProgram.Destroy();
        return false;
    }
    ValidProgram.Destroy();
    TELOS_LOG(LogCore, Info,
        "[RenderTest/ShaderValidation] Matching vertex/pixel signatures accepted.");

    const ERenderGraphicsAPI GraphicsAPI = Device->GetGraphicsAPI();
    if (GraphicsAPI == ERenderGraphicsAPI::Direct3D11
        || GraphicsAPI == ERenderGraphicsAPI::Direct3D12)
    {
        FShaderProgram InvalidProgram;
        const FShaderProgramSourceDesc InvalidSource =
            MakeSource(MissingPositionFragmentSource,
                "RenderTestMissingSVPositionRegression");
        const bool bCreated = Factory->CreateProgram(*Device, InvalidSource, InvalidProgram);
        const bool bRejected = !bCreated && !InvalidProgram.IsValid();
        InvalidProgram.Destroy();
        if (!bRejected)
        {
            TELOS_LOG(LogCore, Error,
                "[RenderTest/ShaderValidation] D3D accepted a pixel signature that skips the leading SV_Position vertex output.");
            return false;
        }
        TELOS_LOG(LogCore, Info,
            "[RenderTest/ShaderValidation] D3D correctly rejected the missing-SV_Position signature before RHI shader-module creation.");
    }

    constexpr const char* UnsupportedVertexInputSource = R"(
        struct VertexInput
        {
            float3 Position : POSITION;
            float2 UV : TEXCOORD3;
        };

        struct VertexOutput
        {
            float4 Position : SV_Position;
            float4 Color : COLOR0;
        };

        [shader("vertex")]
        VertexOutput VSMain(VertexInput Input)
        {
            VertexOutput Output;
            Output.Position = float4(Input.Position, 1.0);
            Output.Color = float4(Input.UV, 0.0, 1.0);
            return Output;
        }
    )";

    FShaderProgram UnsupportedInputProgram;
    FShaderProgramSourceDesc UnsupportedInputSource =
        MakeSource(MatchingFragmentSource, "RenderTestUnsupportedVertexInput");
    UnsupportedInputSource.VertexSource = UnsupportedVertexInputSource;
    const bool bUnsupportedInputCreated =
        Factory->CreateProgram(*Device, UnsupportedInputSource, UnsupportedInputProgram);
    const bool bUnsupportedInputRejected =
        !bUnsupportedInputCreated && !UnsupportedInputProgram.IsValid();
    UnsupportedInputProgram.Destroy();
    if (!bUnsupportedInputRejected)
    {
        TELOS_LOG(LogCore, Error,
            "[RenderTest/ShaderValidation] Unsupported TEXCOORD3 vertex input was not rejected.");
        return false;
    }

    TELOS_LOG(LogCore, Info,
        "[RenderTest/ShaderValidation] Unsupported vertex attributes are rejected explicitly.");
    return true;
}

bool RRenderTestEngine::CreateTestProgram(FShaderProgram& OutProgram)
{
    FRenderDevice* Device = GetRenderDevice();
    IShaderProgramFactory* ShaderFactory = GetShaderProgramFactory();
    if (!Device || !ShaderFactory)
        return false;

    const FShaderProgramSourceDesc Source = MakeGraphicsProgramSource(UniformAllocatorStress);
    if (!ShaderFactory->CreateProgram(*Device, Source, OutProgram)
        || !OutProgram.IsValid())
    {
        return false;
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
    const auto Indices = MakeTestIndexBufferData();

    FRenderVertexBufferDesc VertexDesc;
    VertexDesc.DebugName = "RenderTestSharedTriangleVertices";
    VertexDesc.Size = static_cast<uint32_t>(sizeof(Vertices));
    VertexDesc.Layout.Stride = static_cast<uint16_t>(sizeof(FRenderTestVertex));
    VertexDesc.Layout.AttributeCount = 5;
    VertexDesc.Layout.Attributes[0] = {
        ERenderVertexElement::Position,
        ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Position))
    };
    VertexDesc.Layout.Attributes[1] = {
        ERenderVertexElement::Normal,
        ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Normal))
    };
    VertexDesc.Layout.Attributes[2] = {
        ERenderVertexElement::TexCoord0,
        ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV0))
    };
    VertexDesc.Layout.Attributes[3] = {
        ERenderVertexElement::TexCoord1,
        ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV1))
    };
    VertexDesc.Layout.Attributes[4] = {
        ERenderVertexElement::Color0,
        ERenderVertexFormat::UNorm8x4,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Color))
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
                    if (!RunShaderValidationTests())
                    {
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Shader validation regression tests failed.");
                        return false;
                    }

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
    FShaderUniformDesc WorldTransformsDesc;
    WorldTransformsDesc.Name = "u_worldTransforms";
    FShaderUniformDesc SamplerDesc;
    SamplerDesc.Name = "u_baseColorSampler";

    if (!ViewProjectionUniform.Create(ViewProjectionDesc))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to initialize uniform '{}'.",
            ViewProjectionDesc.Name.CStr());
        return false;
    }
    if (!WorldTransformsUniform.Create(WorldTransformsDesc))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to initialize uniform '{}'.",
            WorldTransformsDesc.Name.CStr());
        return false;
    }
    if (!BaseColorSampler.Create(SamplerDesc))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Failed to initialize sampler '{}'.",
            SamplerDesc.Name.CStr());
        return false;
    }
    if (!TestProgram->FindUniformBinding("u_time"))
    {
        TELOS_LOG(LogCore, Error, "[RenderTest] Shared procedural program is missing uniform 'u_time'.");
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
    // This 80-instance grid is an opaque batching benchmark. Alpha blending is
    // covered independently by the visual blend tests; keeping this scene opaque
    // lets the renderer safely combine compatible instances into one draw.
    PipelineState.CullMode = ERenderCullMode::Clockwise;
    PipelineState.bDepthTest = true;
    PipelineState.bDepthWrite = true;
    PipelineState.bBlendEnabled = false;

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

        // Even-indexed primitives each address a unique index range and therefore
        // cannot instance with any other primitive. Odd-indexed primitives cycle
        // through 128 shared ranges. Each shared range is encountered 64 times,
        // interleaved with unique ranges throughout VisiblePrimitives.
        const uint32_t PrimitiveOrdinal = Index / 2;
        const uint32_t TriangleRange = (Index % 2 == 0)
            ? PrimitiveOrdinal
            : TestUniqueDrawCount + (PrimitiveOrdinal % TestInterleavedBatchVariantCount);
        const uint32_t FirstIndex = TriangleRange * 3;
        const FTransform3f WorldTransform = MakeStressWorldTransform(Index);

        Primitive->SetVertexBuffer(TestVertexBuffer);
        Primitive->SetIndexBuffer(TestIndexBuffer);
        Primitive->SetProgram(TestProgram);
        Primitive->SetWorldTransformUniform(WorldTransformsUniform);
        Primitive->SetBaseColor(BaseColorSampler, TestTexture);
        Primitive->SetPipelineState(PipelineState);
        Primitive->SetIndexedGeometryRange(3, FirstIndex);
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
        return true;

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
                        || !ComputePass->BindStorageBuffer(
                            OutputParameter->RegisterSpace,
                            OutputParameter->BindingIndex,
                            OutputBuffer)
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

    return true;
}

bool RRenderTestEngine::RunCopyQueueTest()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    bool bCopied = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [Device, &bCopied]()
        {
            bCopied = Device->ExecuteRHICommand([](IRHIDevice& RHI)
            {
                IRHICommandQueue* CopyQueue = RHI.GetCommandQueue(ERHICommandQueueType::Copy);
                if (!CopyQueue)
                {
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
                DestinationDesc.Usage = ERHIBufferUsageFlags::TransferDestination;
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

                // These buffers use D3D12's fixed-state upload/readback heaps:
                // HOST_UPLOAD is permanently GENERIC_READ and HOST_READBACK is
                // permanently COPY_DEST. They must not be transitioned with
                // resource barriers on the copy queue.
                TELOS_LOG(LogCore, Info, "[TRACE] copy: record start");
                if (!CommandList->CopyBuffer(*Destination, 0, *Source, 0, ByteCount))
                {
                    TELOS_LOG(LogCore, Error, "[TRACE] copy: CopyBuffer failed");
                    return false;
                }
                TELOS_LOG(LogCore, Info, "[TRACE] copy: before End");
                if (!CommandList->End())
                {
                    TELOS_LOG(LogCore, Error, "[TRACE] copy: End failed");
                    return false;
                }
                TELOS_LOG(LogCore, Info, "[TRACE] copy: after End");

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

                TELOS_LOG(LogCore, Info, "[TRACE] copy: success");
                return true;
            });
        });
    TELOS_LOG(LogCore, Info, "[TRACE] copy: command returned");

    if (!bRenderThreadExecuted)
        bCopied = false;

    if (!bCopied)
        TELOS_LOG(LogCore, Error, "[RenderTest] Copy-queue buffer transfer/readback test failed.");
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

    const float TimeSeconds = static_cast<float>(TestTimeSeconds);
    bool bSubmitted = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Target, DrawCount, TimeSeconds, &bSubmitted]()
        {
            bSubmitted = Device->ExecuteRHICommand(
                [this, &Target, DrawCount, TimeSeconds](IRHIDevice&)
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

                    FShaderUniform* TimeUniform = TestProgram->FindUniformBinding("u_time");
                    if (!TimeUniform)
                    {
                        Target.EndFrame();
                        return false;
                    }

                    bool bDrawsSucceeded =
                        Pass->BindVertexBuffer(TestVertexBuffer)
                        && Pass->BindIndexBuffer(TestIndexBuffer)
                        && Pass->BindProgram(TestProgram)
                        && Pass->BindTexture(0, BaseColorSampler, TestTexture)
                        && Pass->SetUniform(*TimeUniform, &TimeSeconds, 1);

                    for (uint32_t Index = 0; bDrawsSucceeded && Index < DrawCount; ++Index)
                    {
                        if (Index > 0 && !Pass->BeginDrawUniforms(true))
                        {
                            bDrawsSucceeded = false;
                            break;
                        }

                        const FMatrix4x4f ViewProjection = MakeTestViewProjection(Index);
                        const FMatrix4x4f WorldTransform = MakeWorldTransform(Index).ToMatrix();
                        if (!Pass->SetUniform(ViewProjectionUniform, &ViewProjection, 1)
                            || !Pass->SetUniform(WorldTransformsUniform, &WorldTransform, 1)
                            || !Pass->DrawIndexed(3, 0))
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
    bool bDetailedFailureLogged = false;
    const bool bRenderThreadExecuted = ExecuteRenderThreadCommand(
        [this, Device, &Target, ColorTexture, &bReadbackValid, &bDetailedFailureLogged]()
        {
            bReadbackValid = Device->ExecuteRHICommand(
                [this, &Target, ColorTexture, &bDetailedFailureLogged](IRHIDevice& RHI)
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
                    const bool bProceduralColorVariation = ColoredPixelCount > 0
                        && ((static_cast<uint32_t>(MaxColor[0]) - MinColor[0] >= 12)
                            || (static_cast<uint32_t>(MaxColor[1]) - MinColor[1] >= 12)
                            || (static_cast<uint32_t>(MaxColor[2]) - MinColor[2] >= 12));
                    // The source texel remains a known neutral gray. The rendered
                    // result must cover the expected geometry and show a wider RGB
                    // range, proving the procedural field, vertex color and lighting
                    // inputs all contribute to the material output.
                    const bool bPassed = bSourceTextureIsNeutralGray
                        && ColoredPixelCount >= 100
                        && ColoredWidth >= 250
                        && ColoredHeight >= 80
                        && bProceduralColorVariation;
                    if (!bPassed)
                    {
                        bDetailedFailureLogged = true;
                        TELOS_LOG(LogCore, Error,
                            "[RenderTest] Offscreen readback failed: source RGBA={} {} {} {} "
                            "(expected 192 192 192 255); non-clear pixels={}, bounds={}x{}, "
                            "RGB range R={}..{}, G={}..{}, B={}..{}, variation={}.",
                            SourceR, SourceG, SourceB, SourceA,
                            ColoredPixelCount, ColoredWidth, ColoredHeight,
                            MinColor[0], MaxColor[0], MinColor[1], MaxColor[1],
                            MinColor[2], MaxColor[2], bProceduralColorVariation);
                    }
                    return bPassed;
                });
        });

    if ((!bRenderThreadExecuted || !bReadbackValid) && !bDetailedFailureLogged)
        TELOS_LOG(LogCore, Error,
            "[RenderTest] Offscreen pixel readback could not complete or validate the rendered workload.");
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
    Desc.Layout.AttributeCount = 5;
    Desc.Layout.Attributes[0] = {
        ERenderVertexElement::Position, ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Position))};
    Desc.Layout.Attributes[1] = {
        ERenderVertexElement::Normal, ERenderVertexFormat::Float3,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Normal))};
    Desc.Layout.Attributes[2] = {
        ERenderVertexElement::TexCoord0, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV0))};
    Desc.Layout.Attributes[3] = {
        ERenderVertexElement::TexCoord1, ERenderVertexFormat::Float2,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, UV1))};
    Desc.Layout.Attributes[4] = {
        ERenderVertexElement::Color0, ERenderVertexFormat::UNorm8x4,
        static_cast<uint16_t>(offsetof(FRenderTestVertex, Color))};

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
    return true;
}

bool RRenderTestEngine::ReplaceIndexBuffer()
{
    FRenderDevice* Device = GetRenderDevice();
    if (!Device)
        return false;

    const auto Indices = MakeTestIndexBufferData();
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
    return true;
}

void RRenderTestEngine::Tick(const FFrameTime& FrameTime)
{
    RDefaultEngine::Tick(FrameTime);
    if (!bRenderTestsInitialized || !GetRenderDevice() || !GetRenderDevice()->IsInitialized())
        return;

    ++TestFrameNumber;
    // u_time for the offscreen stress loop must follow real elapsed time,
    // matching the scene renderer's wall-clock u_time accumulation.
    TestTimeSeconds = std::isfinite(FrameTime.TimeSeconds)
        ? std::fmod(std::max(0.0, FrameTime.TimeSeconds), 4096.0)
        : 0.0;

    // Run offscreen validation for the first five frames only. These targets
    // are not part of the steady-state benchmark unless stress is requested.
    const bool bRunOffscreenStress =
        ContinuousOffscreenStress || TestFrameNumber <= 5;
    if (bRunOffscreenStress)
    {
        if (OffscreenTargetA.IsValid())
        {
            const bool bOffA = RenderOffscreenTarget(*OffscreenTargetA, TestOffscreenDrawCount);
            if (!bOffA)
            {
                TELOS_LOG(LogCore, Error, "[RenderTest] Offscreen target A failed to record or submit its draw workload.");
                RequestExit(1);
                return;
            }
            else if (TestFrameNumber == 1 && !bOffscreenReadbackAttempted)
            {
                bOffscreenReadbackAttempted = true;
                ValidateOffscreenReadback(*OffscreenTargetA);
            }
        }

        const bool bOffB = OffscreenTargetB.IsValid()
            && RenderOffscreenTarget(*OffscreenTargetB, TestOffscreenDrawCount);
        if (OffscreenTargetB.IsValid() && !bOffB)
        {
            TELOS_LOG(LogCore, Error, "[RenderTest] Offscreen target B failed to record or submit its draw workload.");
            RequestExit(1);
            return;
        }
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
        if (!bComputeFencePassed)
            TELOS_LOG(LogCore, Error, "[RenderTest] Compute resource retention fence failed.");
    }

    if (TestFrameNumber == 2 && !ReplaceVertexBuffer())
        TELOS_LOG(LogCore, Error, "[RenderTest] Vertex buffer replacement failed.");
    if (TestFrameNumber == 3 && !ReplaceIndexBuffer())
        TELOS_LOG(LogCore, Error, "[RenderTest] Index buffer replacement failed.");
    if (TestFrameNumber == 4 && !ReplaceTexture())
        TELOS_LOG(LogCore, Error, "[RenderTest] Texture replacement failed.");
    if (TestFrameNumber == 5 && !ReplaceProgram())
        TELOS_LOG(LogCore, Error, "[RenderTest] Program replacement failed.");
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
