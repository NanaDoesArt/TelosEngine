// Built-in depth-only shader used by the scene renderer's directional shadow pass.

cbuffer ShadowViewParameters
{
    float4x4 u_shadowViewProjection;
};

cbuffer ShadowObjectParameters
{
    float4x4 u_shadowWorldTransform;
};

struct VertexInput
{
    float3 Position : POSITION;
};

[shader("vertex")]
float4 VSMain(VertexInput input) : SV_Position
{
    const float4 WorldPosition = mul(
        float4(input.Position, 1.0), u_shadowWorldTransform);
    return mul(WorldPosition, u_shadowViewProjection);
}

[shader("fragment")]
void PSMain()
{
}
