// LatticeMotion.vs.hlsl for the masked materials, whose pixel shader needs all that a surface reads (ADR-0026,
// section 7).
#include "MaskInterpolants.hlsli"
#include "SurfaceVertex.hlsli"

LatticeMaskInterpolants main(VertexInput input)
{
    LatticeMaskInterpolants output;
    output.surface  = latticeInterpolants(input);
    output.current  = mul(latticeStillViewProjection, mul(latticeWorld, float4(input.position, 1.0)));
    output.previous = mul(latticePreviousViewProjection, mul(latticePreviousWorld, float4(input.position, 1.0)));
    return output;
}
