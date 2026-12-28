// What the vertex shaders of the surfaces share: LatticeSurface and LatticeMotionMask.
#ifndef LATTICE_SURFACE_VERTEX_HLSLI
#define LATTICE_SURFACE_VERTEX_HLSLI
#include "SurfaceBefore.hlsli"

// A renderer::Vertex.
struct VertexInput
{
    float3 position : ATTRIBUTE0;
    float3 normal   : ATTRIBUTE1;
    float2 uv       : ATTRIBUTE2;
    float4 tangent  : ATTRIBUTE3;
};

LatticeInterpolants latticeInterpolants(VertexInput input)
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

#endif
