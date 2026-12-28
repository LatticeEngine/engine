// The vertex shader of every surface (ADR-0021, section 5).
#include "SurfaceVertex.hlsli"

LatticeInterpolants main(VertexInput input)
{
    return latticeInterpolants(input);
}
