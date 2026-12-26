// Where the sky was in the previous image, minus where it is, in fractions of the image, as LatticeMotion.ps.hlsl
// does for the objects (ADR-0025, section 3). It is infinitely far: only the rotation of the camera moves it.
#include "Sky.hlsli"

float2 place(float4 clip)
{
    return float2(clip.x, -clip.y) / clip.w * 0.5 + 0.5;
}

float2 main(float4 position : SV_Position) : SV_Target
{
    const float4 direction = float4(directionOf(position), 0.0);   // 0: a direction, that a translation does not change
    const float4 previous = mul(previousViewProjection, direction);
    // It was behind the camera: outside the previous image.
    if (previous.w <= 0.0)
        return float2(2.0, 2.0);
    return place(previous) - place(mul(viewProjection, direction));
}
