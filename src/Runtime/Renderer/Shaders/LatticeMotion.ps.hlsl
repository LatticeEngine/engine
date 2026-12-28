// The motion of the objects that have no holes: see SurfaceMask.hlsli for the others.
#include "Motion.hlsli"

float2 main(float4 current : CURRENT, float4 previous : PREVIOUS) : SV_Target
{
    return latticeMotion(current, previous);
}
