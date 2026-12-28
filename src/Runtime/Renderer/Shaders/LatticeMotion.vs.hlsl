// The first pass over the objects: their depth, and how far each pixel moved since the previous image
// (ADR-0023, section 3).
#include "SurfaceBefore.hlsli"

struct Output
{
    float4 current  : CURRENT;    // on the screen, without the jitter
    float4 previous : PREVIOUS;   // the same in the previous image
    float4 position : SV_Position;
};

// The other fields of a renderer::Vertex are not read.
Output main(float3 position : ATTRIBUTE0)
{
    Output output;
    float4 worldPosition;
    precise float4 clipPosition;
    latticePlace(position, worldPosition, clipPosition);
    output.current  = mul(latticeStillViewProjection, worldPosition);
    output.previous = mul(latticePreviousViewProjection, mul(latticePreviousWorld, float4(position, 1.0)));
    output.position = clipPosition;
    return output;
}
