// Default GPU shader for the Surface draw-list renderer.
// SurfaceCore supplies premultiplied vertex colors and RGBA8 texture data.

cbuffer SurfaceDrawParameters
{
    float2 u_viewSize;
    float2 u_translation;
    float4x4 u_transform;
};

Texture2D<float4> u_texture;
SamplerState u_sampler;

struct VertexInput
{
    float2 Position : POSITION;
    float4 Color : COLOR0;
    float2 UV : TEXCOORD0;
};

struct VertexOutput
{
    // D3D requires pixel-stage inputs to match the ordered prefix of the
    // preceding stage's outputs. Keep interpolants consumed by PSMain first.
    float4 Color : COLOR0;
    float2 UV : TEXCOORD0;
    float4 Position : SV_Position;
};

[shader("vertex")]
VertexOutput VSMain(VertexInput input)
{
    VertexOutput output;
    float4 transformed = mul(u_transform, float4(input.Position, 0.0, 1.0));
    transformed.xy += u_translation;

    float2 ndc;
    ndc.x = (transformed.x / u_viewSize.x) * 2.0 - 1.0;
    ndc.y = 1.0 - (transformed.y / u_viewSize.y) * 2.0;
    output.Position = float4(ndc, 0.0, 1.0);
    output.Color = input.Color;
    output.UV = input.UV;
    return output;
}

struct FragmentInput
{
    float4 Color : COLOR0;
    float2 UV : TEXCOORD0;
};

[shader("fragment")]
float4 PSMain(FragmentInput input) : SV_Target0
{
    const float4 TextureColor = u_texture.Sample(u_sampler, input.UV);
    return input.Color * TextureColor;
}
