// The vertex shader of every surface (ADR-0021, section 5).
#include "SurfaceBefore.hlsli"

// A renderer::Vertex.
struct VertexInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float2 uv       : TEXCOORD;
    float4 tangent  : TANGENT;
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
    // On the surface, it follows it: the matrix of the positions, not the one of the normals. A mirror
    // turns the image over.
    output.tangent       = float4(mul((float3x3)latticeWorld, input.tangent.xyz), input.tangent.w * latticeSide);
    output.position      = clipPosition;
    return output;
}
