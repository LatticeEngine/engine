// The part of the light that is left after its way through the air, from each height and in each direction, up to
// space (ADR-0025, section 3).
#include "Atmosphere.hlsli"

cbuffer Settings : register(b0)
{
    float3 groundColor;
    float  haze;
    float  sunCosine;
    float  cameraHeight;
};
RWTexture2D<float4> result : register(u0);

static const uint kSteps = 64;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    // The opposite of transmittancePlace.
    const float2 place = float2(id.xy) / (kTransmittanceSize - 1.0);
    const float farthest = sqrt(aboveGround(kAirHeight));
    const float toHorizon = place.y * farthest;
    const float height = toHorizon * toHorizon / (sqrt(kPlanetRadius * kPlanetRadius + toHorizon * toHorizon) + kPlanetRadius);
    const float shortest = kAirHeight - height;
    const float length = lerp(shortest, toHorizon + farthest, place.x);
    const float cosine = length <= 0.0 ? 1.0 : clamp((farthest * farthest - toHorizon * toHorizon - length * length)
        / (2.0 * (kPlanetRadius + height) * length), -1.0, 1.0);

    // The dense air is at the start: the steps are small there, and larger and larger.
    float3 lost = 0.0;
    float from = 0.0;
    for (uint i = 1; i <= kSteps; ++i)
    {
        const float part = float(i) / kSteps;
        const float to = length * part * part;
        lost += airAt(heightAfter(height, cosine, (from + to) * 0.5), haze).extinction * (to - from);
        from = to;
    }
    result[id.xy] = float4(exp(-lost), 1.0);
}
