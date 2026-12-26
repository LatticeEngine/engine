// Draws the sky, the ground of the planet and the disc of the sun behind the objects (ADR-0025, section 3).
#include "Atmosphere.hlsli"
#include "Sky.hlsli"

Texture2D<float4> transmittance : register(t0);
Texture2D<float4> view          : register(t1);   // for a sun of 1 lux
SamplerState      linearClamp   : register(s0);

float4 main(float4 position : SV_Position) : SV_Target
{
    const float3 direction = directionOf(position);
    float3 light = skyFrom(view, linearClamp, direction, toSun, height);

    // The disc, seen through the air: the bottom of a low sun is redder than its top.
    if (direction.y > horizonCosine(height) && distance(direction, toSun) < discSize)
        light += transmittance.SampleLevel(linearClamp, transmittancePlace(height, direction.y), 0.0).rgb * discLuminance;

    // No more than the largest 16-bit float: the sun is far above it.
    return float4(min(light * illuminance, 65504.0), 1.0);
}
