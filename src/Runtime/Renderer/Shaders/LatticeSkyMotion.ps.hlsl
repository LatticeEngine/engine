// Where the sky was in the previous image, minus where it is, in fractions of the image, as LatticeMotion.ps.hlsl
// does for the objects (ADR-0025, section 3). It is infinitely far: only the rotation of the camera moves it.
#include "Motion.hlsli"
#include "Sky.hlsli"

float2 main(float4 position : SV_Position) : SV_Target
{
    const float4 direction = float4(directionOf(position), 0.0);   // 0: a direction, that a translation does not change
    return latticeMotion(mul(viewProjection, direction), mul(previousViewProjection, direction));
}
