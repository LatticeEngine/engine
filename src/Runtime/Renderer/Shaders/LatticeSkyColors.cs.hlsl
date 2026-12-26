// The light a surface receives from the whole sky, by the side it faces, in 9 colours: spherical harmonics (ADR-0025,
// section 4). After Ravi Ramamoorthi and Pat Hanrahan, "An Efficient Representation for Irradiance Environment Maps"
// (2001). SkyLighting.hlsli reads them.
#include "CubeFaces.hlsli"

TextureCube<float4> sky         : register(t0);   // the copies made by LatticeSkyCube.cs.hlsl
SamplerState        linearClamp : register(s0);
RWTexture2D<float4> colors      : register(u0);

static const float kLevel = 3.0;   // the smallest copy: the light received is very smooth
static const uint  kSize  = 16;    // of its faces

static const uint  kThreads = 64;

groupshared float4 parts[kThreads * 9];   // what each thread found for each colour; w: the part of the sphere

[numthreads(64, 1, 1)]
void main(uint self : SV_GroupIndex)
{
    // Each thread reads some of the pixels.
    float4 sums[9];
    for (uint k = 0; k < 9; ++k)
        sums[k] = 0.0;
    for (uint i = self; i < 6 * kSize * kSize; i += kThreads)
    {
        const float2 place = (float2(i % kSize, i / kSize % kSize) + 0.5) / kSize * 2.0 - 1.0;
        const float3 d = directionOf(i / (kSize * kSize), place);
        const float square = 1.0 + dot(place, place);
        const float part = 1.0 / (square * sqrt(square));   // of the sphere: a pixel near a corner covers less of it
        const float shapes[9] = { 1.0, d.y, d.z, d.x, d.x * d.y, d.y * d.z, 3.0 * d.z * d.z - 1.0, d.x * d.z, d.x * d.x - d.y * d.y };
        const float3 light = sky.SampleLevel(linearClamp, d, kLevel).rgb * part;
        for (uint k = 0; k < 9; ++k)
            sums[k] += float4(light * shapes[k], part);
    }
    for (uint c = 0; c < 9; ++c)
        parts[self * 9 + c] = sums[c];
    GroupMemoryBarrierWithGroupSync();

    if (self >= 9)
        return;
    float4 sum = 0.0;
    for (uint t = 0; t < kThreads; ++t)
        sum += parts[t * 9 + self];
    // The square of the factor of each harmonic, times what the cosine of the light leaves of it: 1, 2/3 and 1/4.
    static const float kScales[9] = {
        0.0795775, 0.2387324 * 2.0 / 3.0, 0.2387324 * 2.0 / 3.0, 0.2387324 * 2.0 / 3.0,
        1.1936621 / 4.0, 1.1936621 / 4.0, 0.0994718 / 4.0, 1.1936621 / 4.0, 0.2984155 / 4.0 };
    colors[uint2(self, 0)] = float4(sum.rgb * (4.0 * 3.14159265 / sum.w) * kScales[self], 1.0);
}
