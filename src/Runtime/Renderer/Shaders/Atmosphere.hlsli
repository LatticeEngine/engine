// The air of the Earth (ADR-0025, section 3). The same formulas as in Private/source/Renderer/Atmosphere.cpp, in
// kilometres. After Sebastien Hillaire, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique"
// (2020), and Eric Bruneton, "Precomputed Atmospheric Scattering" (2008).
#ifndef LATTICE_ATMOSPHERE_HLSLI
#define LATTICE_ATMOSPHERE_HLSLI

static const float kPi           = 3.14159265;
static const float kPlanetRadius = 6360.0;    // from its centre to the ground
static const float kAirHeight    = 100.0;     // above, there is no air left
static const float kSunRadius    = 0.00465;   // of its disc, in radians

// The size of each image, as in AtmosphereImages.h.
static const float2 kTransmittanceSize = float2(256.0, 64.0);
static const float2 kScatteredSize     = float2(32.0, 32.0);
static const uint2  kViewSize          = uint2(192, 108);

// What one kilometre of air does to the light.
struct Air
{
    float3 byAir;        // the part scattered by the air itself, most of it blue
    float3 byDust;       // the part scattered by the dust, most of it forward
    float3 extinction;   // the part lost: scattered, or absorbed
};

Air airAt(float height, float haze)
{
    const float air   = exp(-height / 8.0);
    const float dust  = exp(-height / 1.2) * haze;
    const float ozone = max(0.0, 1.0 - abs(height - 25.0) / 15.0);

    Air result;
    result.byAir      = float3(0.005802, 0.013558, 0.033100) * air;
    result.byDust     = 0.003996 * dust;
    result.extinction = result.byAir + 0.004440 * dust + float3(0.000650, 0.001881, 0.000085) * ozone;
    return result;
}

// The square of the distance to the centre of the planet, minus the one of the ground. Subtracting the squares would
// lose the digits.
float aboveGround(float height)
{
    return height * (2.0 * kPlanetRadius + height);
}

// The height of a point, a distance away in a direction whose cosine with the vertical is given.
float heightAfter(float height, float cosine, float distance)
{
    const float above = max(0.0, aboveGround(height) + distance * distance + 2.0 * (kPlanetRadius + height) * distance * cosine);
    return above / (sqrt(kPlanetRadius * kPlanetRadius + above) + kPlanetRadius);
}

// A direction with a smaller cosine meets the ground.
float horizonCosine(float height)
{
    return -sqrt(aboveGround(height)) / (kPlanetRadius + height);
}

float distanceToSpace(float height, float cosine)
{
    const float along = (kPlanetRadius + height) * cosine;
    return sqrt(along * along + aboveGround(kAirHeight) - aboveGround(height)) - along;
}

// Of a direction that meets the ground.
float distanceToGround(float height, float cosine)
{
    const float along = -(kPlanetRadius + height) * cosine;
    const float above = aboveGround(height);
    return above / max(along + sqrt(max(along * along - above, 0.0)), 1e-6);
}

// From 0 to 1, the centre of the first pixel to the one of the last: the values at both ends are exact.
float2 toPixelCenters(float2 place, float2 size)
{
    return (place * (size - 1.0) + 0.5) / size;
}

// Where the transmittance is in its image, for a direction that does not meet the ground. Columns: how far space is,
// from the vertical to the horizon. Rows: how far the horizon is, from the ground up. Both change the most near the
// horizon, where the light does too.
float2 transmittancePlace(float height, float cosine)
{
    const float farthest = sqrt(aboveGround(kAirHeight));
    const float toHorizon = sqrt(aboveGround(height));
    const float shortest = kAirHeight - height;
    const float longest = toHorizon + farthest;
    const float place = (distanceToSpace(height, cosine) - shortest) / max(longest - shortest, 1e-6);
    return toPixelCenters(saturate(float2(place, toHorizon / farthest)), kTransmittanceSize);
}

// The part of the light of the sun that gets to a point. It fades to 0 while the disc crosses the horizon.
float3 sunTransmittance(Texture2D<float4> transmittance, SamplerState linearClamp, float height, float cosine)
{
    const float horizon = horizonCosine(height);
    const float visible = saturate((cosine - horizon) / (2.0 * kSunRadius) + 0.5);
    return transmittance.SampleLevel(linearClamp, transmittancePlace(height, max(cosine, horizon)), 0.0).rgb * visible;
}

// Where the light scattered several times is in its image.
float2 scatteredPlace(float height, float sunCosine)
{
    return toPixelCenters(saturate(float2(sunCosine * 0.5 + 0.5, height / kAirHeight)), kScatteredSize);
}

// The sky or the ground in a direction of the world, of length 1, read from the image of LatticeSkyView.cs.hlsl.
float3 skyFrom(Texture2D<float4> view, SamplerState linearClamp, float3 direction, float3 toSun, float height)
{
    const float2 flat = direction.xz;
    const float2 sunFlat = toSun.xz;
    // atan2 keeps its precision everywhere, acos does not.
    const float angle = atan2(length(flat), direction.y);   // from the vertical
    const float toHorizon = acos(horizonCosine(height));
    const bool meetsGround = angle > toHorizon;
    const float2 turned = float2(dot(flat, sunFlat), abs(flat.x * sunFlat.y - flat.y * sunFlat.x));
    // 0 straight up, or with the sun there: every column is then the same.
    const float around = dot(turned, turned) < 1e-20 ? 0.0 : atan2(turned.y, turned.x);
    const float row = meetsGround ? sqrt(saturate((angle - toHorizon) / (kPi - toHorizon))) : 1.0 - sqrt(saturate(1.0 - angle / toHorizon));
    const float half = kViewSize.y / 2;
    const float2 pixel = float2(around / kPi * (kViewSize.x - 1.0), row * (half - 1.0) + (meetsGround ? half : 0.0)) + 0.5;
    return view.SampleLevel(linearClamp, pixel / float2(kViewSize), 0.0).rgb;
}

#endif
