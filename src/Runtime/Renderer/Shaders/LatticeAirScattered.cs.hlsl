// The light scattered two times or more, for each height and each angle of the sun, for a sun of 1 lux (ADR-0025,
// section 3). After so many turns, it comes from everywhere: one colour is enough. Without it, the sky would be too
// dark, and green when the sun is low.
#include "Atmosphere.hlsli"

cbuffer Settings : register(b0)
{
    float3 groundColor;
    float  haze;
    float  sunCosine;
    float  cameraHeight;
};
Texture2D<float4>   transmittance : register(t0);
SamplerState        linearClamp   : register(s0);
RWTexture2D<float4> result        : register(u0);

static const uint2 kDirections = uint2(8, 32);   // around the vertical, and from the top to the bottom
static const uint  kSteps = 32;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const float2 place = float2(id.xy) / (kScatteredSize - 1.0);
    const float sunUp = place.x * 2.0 - 1.0;
    const float height = place.y * kAirHeight;
    const float horizon = horizonCosine(height);
    const float2 toSun = float2(sqrt(saturate(1.0 - sunUp * sunUp)), sunUp);   // to the side, and up

    float3 second = 0.0;     // the light scattered twice
    float3 sentBack = 0.0;   // the part of a light that comes from everywhere that is scattered back here
    for (uint d = 0; d < kDirections.x * kDirections.y; ++d)
    {
        // Directions spread evenly over a sphere.
        const float up = 1.0 - 2.0 * (d / kDirections.x + 0.5) / kDirections.y;
        const float side = sqrt(1.0 - up * up) * cos(2.0 * kPi * (d % kDirections.x + 0.5) / kDirections.x);
        const float withSun = side * toSun.x + up * toSun.y;
        const bool meetsGround = up < horizon;
        const float length = meetsGround ? distanceToGround(height, up) : distanceToSpace(height, up);

        float3 left = 1.0;
        float from = 0.0;
        for (uint i = 1; i <= kSteps; ++i)
        {
            const float part = float(i) / kSteps;
            const float to = length * part * part;
            const float middle = (from + to) * 0.5;
            const float there = heightAfter(height, up, middle);
            const float sunThere = clamp(((kPlanetRadius + height) * sunUp + middle * withSun) / (kPlanetRadius + there), -1.0, 1.0);

            const Air air = airAt(there, haze);
            const float3 scattering = air.byAir + air.byDust;
            const float3 kept = exp(-air.extinction * (to - from));
            const float3 seen = left * (1.0 - kept) / max(air.extinction, 1e-9);   // the exact sum over the step
            second += seen * scattering * sunTransmittance(transmittance, linearClamp, there, sunThere) / (4.0 * kPi);
            sentBack += seen * scattering;
            left *= kept;
            from = to;
        }
        if (meetsGround)
        {
            const float sunThere = clamp(((kPlanetRadius + height) * sunUp + length * withSun) / kPlanetRadius, -1.0, 1.0);
            second += left * groundColor / kPi * saturate(sunThere) * sunTransmittance(transmittance, linearClamp, 0.0, sunThere);
        }
    }
    const float count = kDirections.x * kDirections.y;
    second /= count;
    sentBack /= count;
    // The third time, the fourth, and so on, each one smaller by the same part: 1 + x + x^2 + ... = 1 / (1 - x).
    result[id.xy] = float4(second / (1.0 - sentBack), 1.0);
}
