// Unlit receiver overlay for the static RenderTest directional-shadow fixture.
// Vertex alpha controls how strongly the projected silhouette darkens the floor.

cbuffer ViewParameters
{
    float4x4 u_viewProjection;
};

cbuffer ObjectParameters
{
    float4x4 u_worldTransforms[80];
};

struct VertexInput
{
    float3 Position : POSITION;
    float4 Color : COLOR0;
    uint InstanceId : SV_InstanceID;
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
    const float4 WorldPosition = mul(
        float4(input.Position, 1.0),
        u_worldTransforms[input.InstanceId]);
    output.Position = mul(WorldPosition, u_viewProjection);
    output.Color = input.Color;
    return output;
}

[shader("fragment")]
float4 PSMain(VertexOutput input) : SV_Target0
{
    return float4(0.0, 0.0, 0.0, input.Color.a);
}
