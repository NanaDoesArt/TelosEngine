// Shared authored graphics shader for the RenderTest project.
//
// The SceneRenderer supplies u_viewProjection, u_time, and the per-instance
// u_worldTransforms array. Material parameters and textures are resolved from
// the project's RMaterial/RMaterialInstance assets.

cbuffer ViewParameters
{
    float4x4 u_viewProjection;
    float u_time;
    uint u_lightCount;
    float2 u_animationPadding;
    float4 u_viewPosition;
    float4 u_lightPositionType[32];
    float4 u_lightDirectionIntensity[32];
    float4 u_lightColorRadius[32];
};

cbuffer ObjectParameters
{
    float4x4 u_worldTransforms[80];
};

// This large block belongs only to the allocator-stress entry point. Keeping it
// separate prevents normal VSMain draws from inheriting its 16 KiB descriptor range.
cbuffer UniformAllocatorStressParameters
{
    float4 u_padding[1024];
};

cbuffer MaterialParameters
{
    float4 u_tint;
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

VertexOutput BuildSceneVertex(VertexInput input, float allocatorPadding)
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
    output.Position.x += allocatorPadding * 0.000001;
    output.WorldPosition = worldPosition.xyz;
    output.WorldNormal = normalize(mul(
        float4(input.Normal, 0.0),
        u_worldTransforms[input.InstanceId]).xyz);
    output.UV0 = input.UV0;
    output.UV1 = input.UV1;
    output.Color = input.Color;
    output.VertexLookup = u_baseColorTexture.SampleLevel(
        u_baseColorSampler, input.UV0, 0.0);
    return output;
}

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    return BuildSceneVertex(input, 0.0);
}

[shader("vertex")]
VertexOutput VSUniformAllocatorStress(VertexInput input)
{
    // This entry point deliberately keeps a large reflected uniform block alive
    // so the RenderCore dynamic-uniform allocator is exercised through materials.
    return BuildSceneVertex(input, u_padding[1023].x);
}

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

float4 ShadeScene(PixelInput input)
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
    float3 ViewDirection = normalize(u_viewPosition.xyz - input.WorldPosition);

    float3 Surface = Albedo.rgb * input.VertexLookup.rgb
        * input.Color.rgb * u_tint.rgb;
    float3 DirectLighting = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint LightIndex = 0; LightIndex < min(u_lightCount, 32u); ++LightIndex)
    {
        const float4 PositionType = u_lightPositionType[LightIndex];
        const float4 DirectionIntensity = u_lightDirectionIntensity[LightIndex];
        const float4 ColorRadius = u_lightColorRadius[LightIndex];

        float3 ToLight;
        float Attenuation = 1.0;
        if (PositionType.w < 0.5)
        {
            // Directional component direction describes the direction light rays travel.
            ToLight = normalize(-DirectionIntensity.xyz);
        }
        else
        {
            const float3 ToPoint = PositionType.xyz - input.WorldPosition;
            const float DistanceSquared = max(dot(ToPoint, ToPoint), 1.0e-6);
            const float Distance = sqrt(DistanceSquared);
            const float Range = max(ColorRadius.w, 1.0e-3);
            ToLight = ToPoint * rsqrt(DistanceSquared);
            const float RangeFade = saturate(1.0 - Distance / Range);
            Attenuation = RangeFade * RangeFade;
        }

        const float NDotL = saturate(dot(Normal, ToLight));
        const float3 HalfVector = normalize(ToLight + ViewDirection);
        const float Specular = pow(saturate(dot(Normal, HalfVector)), 24.0) * 0.12;
        DirectLighting += ColorRadius.rgb * DirectionIntensity.w
            * (NDotL + Specular) * Attenuation;
    }

    const float3 AmbientLighting = float3(0.08, 0.08, 0.08);
    const float Fresnel = pow(1.0 - saturate(dot(Normal, ViewDirection)), 3.0);
    float3 Color = Surface * (AmbientLighting + DirectLighting)
        + Palette * (0.10 + 0.22 * Field)
        + Fresnel * float3(0.08, 0.24, 0.36);

    float Alpha = Albedo.a * input.VertexLookup.a * input.Color.a * u_tint.a
        * (0.70 + 0.25 * (
            0.5 + 0.5 * sin(u_time * 1.1 + Radius * 16.0)));
    return float4(saturate(Color), Alpha);
}

[shader("fragment")]
float4 PSMain(PixelInput input) : SV_Target0
{
    return ShadeScene(input);
}

[shader("fragment")]
float4 PSAlternate(PixelInput input) : SV_Target0
{
    float4 Color = ShadeScene(input);
    Color.rgb = lerp(Color.rgb, float3(1.0, 0.20, 0.55), 0.22);
    return Color;
}

// Simple reference-triangle path. It consumes only POSITION and COLOR0 and
// returns the interpolated authored vertex colors unchanged.
struct VertexColorOutput
{
    float4 Position : SV_Position;
    float4 Color : COLOR0;
};

[shader("vertex")]
VertexColorOutput VSVertexColor(VertexInput input)
{
    VertexColorOutput output;
    float4 WorldPosition = mul(
        float4(input.Position, 1.0),
        u_worldTransforms[input.InstanceId]);
    output.Position = mul(WorldPosition, u_viewProjection);
    output.Color = input.Color;
    return output;
}

[shader("fragment")]
float4 PSVertexColor(VertexColorOutput input) : SV_Target0
{
    return input.Color;
}
