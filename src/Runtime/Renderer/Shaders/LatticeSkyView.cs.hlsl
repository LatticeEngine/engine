// The sky and the ground seen from the camera, in every direction, for a sun of 1 lux (ADR-0025, section 3). The
// disc of the sun is not in it: it would be smaller than a pixel.
//
// Columns: around the vertical, from the side of the sun to the opposite one; the other half of the sky is the
// same. Rows: from the zenith to the horizon, then from the horizon straight down, and more of them near the
// horizon, where the colours change the most. No pixel is on both sides of it.
#include "Atmosphere.hlsli"

cbuffer Settings : register(b0)
{
    float3 groundColor;
    float  haze;
    float  sunCosine;
    float  cameraHeight;
};
Texture2D<float4>   transmittance : register(t0);
Texture2D<float4>   scattered     : register(t1);
SamplerState        linearClamp   : register(s0);
RWTexture2D<float4> result        : register(u0);

static const uint kSteps = 40;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= kViewSize))
        return;

    const uint half = kViewSize.y / 2;
    const bool meetsGround = id.y >= half;
    const float toHorizon = acos(horizonCosine(cameraHeight));   // the angle from the vertical
    const float row = float(id.y % half) / (half - 1.0);
    const float angle = meetsGround ? toHorizon + (kPi - toHorizon) * row * row : toHorizon * (1.0 - (1.0 - row) * (1.0 - row));
    const float up = cos(angle);
    const float side = sin(angle) * cos(kPi * id.x / (kViewSize.x - 1.0));
    const float withSun = side * sqrt(saturate(1.0 - sunCosine * sunCosine)) + up * sunCosine;

    // How much of the light turns towards the camera: the air sends as much forward as back, the dust mostly forward.
    const float airPhase = 3.0 / (16.0 * kPi) * (1.0 + withSun * withSun);
    const float g = 0.8;
    const float dustPhase = 3.0 / (8.0 * kPi) * (1.0 - g * g) * (1.0 + withSun * withSun)
        / ((2.0 + g * g) * pow(max(1.0 + g * g - 2.0 * g * withSun, 1e-4), 1.5));

    const float length = meetsGround ? distanceToGround(cameraHeight, up) : distanceToSpace(cameraHeight, up);
    float3 light = 0.0;
    float3 left = 1.0;
    float from = 0.0;
    for (uint i = 1; i <= kSteps; ++i)
    {
        const float part = float(i) / kSteps;
        const float to = length * part * part;
        const float middle = (from + to) * 0.5;
        const float there = heightAfter(cameraHeight, up, middle);
        const float sunThere = clamp(((kPlanetRadius + cameraHeight) * sunCosine + middle * withSun) / (kPlanetRadius + there), -1.0, 1.0);

        const Air air = airAt(there, haze);
        const float3 fromSun = sunTransmittance(transmittance, linearClamp, there, sunThere) * (air.byAir * airPhase + air.byDust * dustPhase);
        const float3 fromAround = scattered.SampleLevel(linearClamp, scatteredPlace(there, sunThere), 0.0).rgb * (air.byAir + air.byDust);
        const float3 kept = exp(-air.extinction * (to - from));
        light += left * (fromSun + fromAround) * (1.0 - kept) / max(air.extinction, 1e-9);   // the exact sum over the step
        left *= kept;
        from = to;
    }
    if (meetsGround)
    {
        const float sunThere = clamp(((kPlanetRadius + cameraHeight) * sunCosine + length * withSun) / kPlanetRadius, -1.0, 1.0);
        light += left * groundColor / kPi * saturate(sunThere) * sunTransmittance(transmittance, linearClamp, 0.0, sunThere);
    }
    result[id.xy] = float4(light, 1.0);
}
