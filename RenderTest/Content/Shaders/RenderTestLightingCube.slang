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
    float4x4 u_directionalShadowViewProjection;
    uint u_hasDirectionalShadow;
    float3 u_shadowPadding;
};

Texture2D<float> u_directionalShadowMap;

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


float DirectionalShadowVisibility(float3 WorldPosition, float NDotL)
{
    if (u_hasDirectionalShadow == 0)
        return 1.0;

    const float4 ShadowClip = mul(
        float4(WorldPosition, 1.0),
        u_directionalShadowViewProjection);
    if (ShadowClip.w <= 0.0)
        return 1.0;

    const float3 ShadowPosition = ShadowClip.xyz / ShadowClip.w;
    // NRI uses a top-left viewport origin on every backend. Clip-space +Y
    // maps to the first texture rows, so sampled texture Y runs opposite to NDC Y.
    const float2 ShadowUV = float2(
        ShadowPosition.x * 0.5 + 0.5,
        0.5 - ShadowPosition.y * 0.5);
    if (any(ShadowUV < 0.0) || any(ShadowUV > 1.0)
        || ShadowPosition.z < 0.0 || ShadowPosition.z > 1.0)
    {
        return 1.0;
    }

    uint ShadowWidth;
    uint ShadowHeight;
    u_directionalShadowMap.GetDimensions(ShadowWidth, ShadowHeight);
    const int2 TextureSize = int2(ShadowWidth, ShadowHeight);
    const int2 CenterPixel = clamp(
        int2(ShadowUV * float2(ShadowWidth, ShadowHeight)),
        int2(0, 0), TextureSize - 1);
    const float DepthBias = max(0.00045, 0.0018 * (1.0 - NDotL));
    const float CompareDepth = ShadowPosition.z - DepthBias;

    float Visibility = 0.0;
    [unroll]
    for (int Y = -1; Y <= 1; ++Y)
    {
        [unroll]
        for (int X = -1; X <= 1; ++X)
        {
            const int2 SamplePixel = clamp(
                CenterPixel + int2(X, Y),
                int2(0, 0), TextureSize - 1);
            const float StoredDepth =
                u_directionalShadowMap.Load(int3(SamplePixel, 0));
            Visibility += CompareDepth <= StoredDepth ? 1.0 : 0.0;
        }
    }
    return lerp(0.42, 1.0, Visibility / 9.0);
}

[shader("fragment")]
float4 PSMain(PixelInput input) : SV_Target0
{
    const float4 Albedo = u_baseColorTexture.Sample(u_baseColorSampler, input.UV0);
    const float3 Normal = normalize(input.WorldNormal);
    const float3 ViewDirection = normalize(u_viewPosition.xyz - input.WorldPosition);

    // The shadow map is only evaluated for the first directional light.
    // Keep its fixed, unrolled PCF taps outside the dynamic light loop: FXC's
    // DXBC compiler rejects that unrolled loop when nested in a [loop] region.
    const uint ActiveLightCount = min(u_lightCount, 32u);
    float DirectionalShadowFactor = 1.0;
    if (ActiveLightCount > 0u && u_lightPositionType[0].w < 0.5)
    {
        const float3 FirstToLight =
            normalize(-u_lightDirectionIntensity[0].xyz);
        const float FirstNDotL = saturate(dot(Normal, FirstToLight));
        DirectionalShadowFactor =
            DirectionalShadowVisibility(input.WorldPosition, FirstNDotL);
    }

    float3 DirectLighting = float3(0.0, 0.0, 0.0);
    [loop]
    for (uint LightIndex = 0; LightIndex < ActiveLightCount; ++LightIndex)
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
        if (LightIndex == 0 && PositionType.w < 0.5)
            Attenuation *= DirectionalShadowFactor;
        DirectLighting += ColorRadius.rgb * DirectionIntensity.w
            * (NDotL + Specular) * Attenuation;
    }

    const float3 AmbientLighting = float3(0.075, 0.075, 0.075);
    const float3 Surface = Albedo.rgb * input.Color.rgb * u_tint.rgb;
    const float3 LitColor = Surface * (AmbientLighting + DirectLighting);
    return float4(saturate(LitColor), Albedo.a * input.Color.a * u_tint.a);
}
