// The vertex shader of every surface (ADR-0021, section 5).
#include "SurfaceBefore.hlsli"

// A renderer::Vertex.
struct VertexInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD;
};

LatticeInterpolants main(VertexInput input)
{
    LatticeInterpolants output;
    const float4 worldPosition = mul(latticeWorld, float4(input.position, 1.0));
    output.worldPosition = worldPosition.xyz;
    output.normal        = mul((float3x3)latticeNormalMatrix, input.normal);
    output.uv            = input.uv;
    output.position      = mul(latticeViewProjection, worldPosition);
    return output;
}
