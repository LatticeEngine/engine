// What a surface receives from the sky, and what it reflects (ADR-0025, sections 4 and 5). Lighting.hlsli comes before.
#ifndef LATTICE_SKY_LIGHTING_HLSLI
#define LATTICE_SKY_LIGHTING_HLSLI

// renderer::SkyLight, for a sun of 1 lux.
TextureCube<float4> LatticeSkyCube         : register(t12);
Texture2D<float4>   LatticeReflectionTable : register(t13);
Texture2D<float4>   LatticeSkyColors       : register(t14);
SamplerState        LatticeSkySampler      : register(s4);

#include "ScreenReflections.hlsli"

static const float LATTICE_SKY_CUBE_LEVELS = 6.0;
static const float LATTICE_REFLECTION_TABLE_SIZE = 64.0;

// The light received from the whole sky by a surface with this normal, divided by pi.
float3 latticeSkyFrom(float3 n)
{
    const float shapes[9] = { 1.0, n.y, n.z, n.x, n.x * n.y, n.y * n.z, 3.0 * n.z * n.z - 1.0, n.x * n.z, n.x * n.x - n.y * n.y };
    float3 sum = 0.0;
    for (int i = 0; i < 9; ++i)
        sum += LatticeSkyColors.Load(int3(i, 0, 0)).rgb * shapes[i];
    return max(sum, 0.0);   // so few colours go a little below 0 on the side opposite to a strong light
}

// The light of the sky and of the objects in the image that leaves towards the camera. After Carmelo Fdez-Aguera, "A
// Multiple-Scattering Microfacet Model for Real-Time Image-based Lighting" (2019): a rough metal keeps the light that its
// tiny mirrors send to each other, and nothing is lost nor made.
float3 latticeReflected(LatticeShading shading, SurfaceInput input, float occlusion)
{
    if (latticeHasSky == 0 && latticeReflectionSteps == 0)
        return float3(0.0, 0.0, 0.0);
    const float roughness = sqrt(sqrt(shading.alpha2));
    const float2 place = (saturate(float2(shading.nDotV, roughness)) * (LATTICE_REFLECTION_TABLE_SIZE - 1.0) + 0.5) / LATTICE_REFLECTION_TABLE_SIZE;
    const float2 parts = LatticeReflectionTable.SampleLevel(LatticeSkySampler, place, 0.0).xy;
    const float3 once = shading.f0 * parts.x + parts.y;             // reflected by one tiny mirror

    const float3 mirrored = reflect(-shading.toCamera, shading.normal);
    float3 seen = 0.0;
    float3 around = 0.0;
    if (latticeHasSky != 0)
    {
        const float left = 1.0 - (parts.x + parts.y);                   // what goes from one to another
        const float3 average = shading.f0 + (1.0 - shading.f0) / 21.0;  // of the reflection, over every angle
        const float3 again = once * average * left / (1.0 - average * left);
        const float3 scattered = shading.diffuse * (1.0 - once - again);
        const float3 light = latticeSkyIlluminance * occlusion;
        seen = LatticeSkyCube.SampleLevel(LatticeSkySampler, mirrored, roughness * (LATTICE_SKY_CUBE_LEVELS - 1.0)).rgb * light;
        around = (again + scattered) * latticeSkyFrom(shading.normal) * light;
    }
    // An object hides the sky. occlusion does not apply to it: the ray went all the way.
    const float4 found = latticeScreenReflection(input.worldPosition, input.normal, shading.toCamera, mirrored, roughness);
    return once * lerp(seen, found.rgb, found.a) + around;
}

#endif
