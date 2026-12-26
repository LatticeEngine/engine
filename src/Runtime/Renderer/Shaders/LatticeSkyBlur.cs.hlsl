// Writes one level of the cube map of the sky: what a mirror of this roughness shows in each direction (ADR-0025,
// section 4). After Brian Karis, "Real Shading in Unreal Engine 4" (2013): the surface is supposed to be seen from the
// front, or the cube would depend on the angle too. After Jaroslav Krivanek and Mark Colbert, "Real-time Shading with
// Filtered Importance Sampling" (2008): each sample reads a copy as small as the part of the sky it stands for.
#include "CubeFaces.hlsli"
#include "Reflections.hlsli"

cbuffer Settings : register(b0)
{
    float3 toSun;         // these two are for LatticeSkyCube.cs.hlsl
    float  height;
    float  roughness;
    uint   size;          // of a face of this level
    uint   sampleCount;
    float  padding;
};
TextureCube<float4>      sky         : register(t0);
SamplerState             linearClamp : register(s0);
RWTexture2DArray<float4> faces       : register(u0);

static const float kPi = 3.14159265;

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= size))
        return;
    uint skySize, skyRows, skyLevels;
    sky.GetDimensions(0, skySize, skyRows, skyLevels);
    const float pixelsPerUnit = 6.0 * skySize * skySize / (4.0 * kPi);   // of solid angle

    const float3 normal = directionOf(id.z, (id.xy + 0.5) / size * 2.0 - 1.0);
    const float3 right = normalize(cross(abs(normal.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0), normal));
    const float3 above = cross(normal, right);
    const float alpha = roughness * roughness;

    float3 sum = 0.0;
    float weight = 0.0;
    for (uint i = 0; i < sampleCount; ++i)
    {
        // Few mirrors lean far, but they can show the bright sky around the sun: more of them are chosen, and each one
        // counts less.
        float2 place = spreadPoint(i, sampleCount);
        const float part = 1.0 - place.x;
        place.x = 1.0 - part * part;
        const float3 mirror = tinyMirror(place, alpha);
        // The light that this mirror sends straight up, along the normal.
        const float3 from = 2.0 * mirror.z * mirror - float3(0.0, 0.0, 1.0);
        if (from.z <= 0.0)
            continue;

        const float spread = mirror.z * mirror.z * (alpha * alpha - 1.0) + 1.0;
        const float chance = alpha * alpha / (kPi * spread * spread) / 4.0 / (2.0 * part);   // for a unit of solid angle
        const float level = 0.5 * log2(pixelsPerUnit / (sampleCount * chance));
        sum += sky.SampleLevel(linearClamp, right * from.x + above * from.y + normal * from.z, max(level, 0.0)).rgb * (from.z * part);
        weight += from.z * part;
    }
    faces[id] = float4(sum / weight, 1.0);
}
