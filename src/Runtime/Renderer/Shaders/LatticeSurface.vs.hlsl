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
    float4 worldPosition;
    precise float4 clipPosition;
    latticePlace(input.position, worldPosition, clipPosition);
    output.worldPosition = worldPosition.xyz;
    output.normal        = mul((float3x3)latticeNormalMatrix, input.normal);
    output.uv            = input.uv;
    output.position      = clipPosition;
    return output;
}
