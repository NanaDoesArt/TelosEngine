// Dedicated inspection shader for the RenderTest lighting-cube scene.
// It uses the same per-view light data and object-transform contract as the
// stress-scene shader, but deliberately omits procedural color animation.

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
    float2 UV0 : TEXCOORD0;
    float4 Color : COLOR0;
};

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    float4 WorldPosition = mul(
        float4(input.Position, 1.0),
        u_worldTransforms[input.InstanceId]);
    output.Position = mul(WorldPosition, u_viewProjection);
    output.WorldPosition = WorldPosition.xyz;
    output.WorldNormal = normalize(mul(
        float4(input.Normal, 0.0),
        u_worldTransforms[input.InstanceId]).xyz);
    output.UV0 = input.UV0;
    output.Color = input.Color;
    return output;
}

struct PixelInput
{
    float4 Position : SV_Position;
    float3 WorldPosition : TEXCOORD1;
    float3 WorldNormal : TEXCOORD2;
    float2 UV0 : TEXCOORD0;
    float4 Color : COLOR0;
};

[shader("fragment")]
float4 PSMain(PixelInput input) : SV_Target0
{
    const float4 Albedo = u_baseColorTexture.Sample(u_baseColorSampler, input.UV0);
    const float3 Normal = normalize(input.WorldNormal);
    const float3 ViewDirection = normalize(u_viewPosition.xyz - input.WorldPosition);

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
            // Directional light direction is the direction travelled by its rays.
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
        const float Specular = pow(
            saturate(dot(Normal, HalfVector)), 40.0) * 0.18;
        DirectLighting += ColorRadius.rgb * DirectionIntensity.w
            * (NDotL + Specular) * Attenuation;
    }

    const float3 AmbientLighting = float3(0.075, 0.075, 0.075);
    const float3 Surface = Albedo.rgb * input.Color.rgb * u_tint.rgb;
    const float3 LitColor = Surface * (AmbientLighting + DirectLighting);
    return float4(saturate(LitColor), Albedo.a * input.Color.a * u_tint.a);
}
