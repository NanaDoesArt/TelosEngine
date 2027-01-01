// Built-in shader for presenting a scene texture through a Surface texture viewport.
// PSMain performs a straight filtered composite; PSMainFXAA applies edge-directed
// anti-aliasing while preserving the unfiltered center alpha.

Texture2D<float4> u_sceneTexture;
SamplerState u_sceneSampler;

struct VertexInput
{
    float2 Position : POSITION;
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
    output.Position = float4(input.Position, 0.0, 1.0);
    output.UV = input.UV;
    return output;
}

struct FragmentInput
{
    float4 Position : SV_Position;
    float2 UV : TEXCOORD0;
};

float Luma(float3 Color)
{
    return dot(Color, float3(0.299, 0.587, 0.114));
}

float4 SampleComposite(FragmentInput input)
{
    return u_sceneTexture.Sample(u_sceneSampler, input.UV);
}

[shader("fragment")]
float4 PSMain(FragmentInput input) : SV_Target0
{
    return SampleComposite(input);
}

float4 ResolveFXAA(FragmentInput input)
{
    float4 Center = SampleComposite(input);
    uint TextureWidth = 0;
    uint TextureHeight = 0;
    u_sceneTexture.GetDimensions(TextureWidth, TextureHeight);
    float2 Texel = 1.0 / float2(TextureWidth, TextureHeight);
    float3 RGBNW = u_sceneTexture.Sample(u_sceneSampler, input.UV + Texel * float2(-1.0, -1.0)).rgb;
    float3 RGBNE = u_sceneTexture.Sample(u_sceneSampler, input.UV + Texel * float2(1.0, -1.0)).rgb;
    float3 RGBSW = u_sceneTexture.Sample(u_sceneSampler, input.UV + Texel * float2(-1.0, 1.0)).rgb;
    float3 RGBSE = u_sceneTexture.Sample(u_sceneSampler, input.UV + Texel * float2(1.0, 1.0)).rgb;
    float LumaNW = Luma(RGBNW);
    float LumaNE = Luma(RGBNE);
    float LumaSW = Luma(RGBSW);
    float LumaSE = Luma(RGBSE);
    float LumaM = Luma(Center.rgb);
    float LumaMin = min(LumaM, min(min(LumaNW, LumaNE), min(LumaSW, LumaSE)));
    float LumaMax = max(LumaM, max(max(LumaNW, LumaNE), max(LumaSW, LumaSE)));
    float2 Direction;
    Direction.x = -((LumaNW + LumaNE) - (LumaSW + LumaSE));
    Direction.y = ((LumaNW + LumaSW) - (LumaNE + LumaSE));
    float DirectionReduce = max((LumaNW + LumaNE + LumaSW + LumaSE) * 0.0625, 1.0 / 128.0);
    float ReciprocalDirectionMin = 1.0 / (min(abs(Direction.x), abs(Direction.y)) + DirectionReduce);
    Direction = clamp(Direction * ReciprocalDirectionMin,
        float2(-8.0, -8.0), float2(8.0, 8.0)) * Texel;
    float3 RGBa = 0.5 * (
        u_sceneTexture.Sample(u_sceneSampler, input.UV + Direction * (1.0 / 3.0 - 0.5)).rgb
        + u_sceneTexture.Sample(u_sceneSampler, input.UV + Direction * (2.0 / 3.0 - 0.5)).rgb);
    float3 RGBb = RGBa * 0.5 + 0.25 * (
        u_sceneTexture.Sample(u_sceneSampler, input.UV + Direction * -0.5).rgb
        + u_sceneTexture.Sample(u_sceneSampler, input.UV + Direction * 0.5).rgb);
    float LumaB = Luma(RGBb);
    float3 Result = (LumaB < LumaMin || LumaB > LumaMax) ? RGBa : RGBb;
    return float4(Result, Center.a);
}

[shader("fragment")]
float4 PSMainFXAA(FragmentInput input) : SV_Target0
{
    return ResolveFXAA(input);
}
