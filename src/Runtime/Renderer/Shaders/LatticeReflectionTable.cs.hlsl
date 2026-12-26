// How much light a surface reflects when the same light comes from everywhere, by the angle it is seen at and by its
// roughness (ADR-0025, section 4). Its colour seen from the front, f0, is left out: the answer is f0 * x + y. With the
// same tiny mirrors as latticeLight, in Lighting.hlsli.
#include "Reflections.hlsli"

RWTexture2D<float4> table : register(u0);

static const uint kSize  = 64;
static const uint kCount = 512;

// Smith: how many tiny mirrors hide the others in a direction, for each one that is seen.
float hidden(float cosine, float alpha)
{
    return (sqrt(1.0 + alpha * alpha * (1.0 - cosine * cosine) / (cosine * cosine)) - 1.0) * 0.5;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const float nDotV = max(id.x / (kSize - 1.0), 1e-3);
    const float roughness = id.y / (kSize - 1.0);
    const float alpha = roughness * roughness;
    const float3 toCamera = float3(sqrt(1.0 - nDotV * nDotV), 0.0, nDotV);
    const float cameraHidden = hidden(nDotV, alpha);

    // Only the tiny mirrors that the camera sees are chosen: the others would give a table a few hundredths too high near
    // grazing angles. After Jonathan Dupuy and Anis Benyoub, "Sampling Visible GGX Normals with Spherical Caps" (2023).
    const float3 stretched = normalize(float3(toCamera.xy * alpha, toCamera.z));
    float2 sum = 0.0;
    for (uint i = 0; i < kCount; ++i)
    {
        const float2 place = spreadPoint(i, kCount);
        const float z = (1.0 - place.x) * (1.0 + stretched.z) - stretched.z;
        const float turn = 2.0 * 3.14159265 * place.y;
        const float side = sqrt(saturate(1.0 - z * z));
        const float3 top = float3(cos(turn) * side, sin(turn) * side, z) + stretched;
        const float3 mirror = normalize(float3(top.xy * alpha, top.z));

        const float vDotH = saturate(dot(toCamera, mirror));
        const float nDotL = 2.0 * vDotH * mirror.z - nDotV;
        if (nDotL <= 0.0)
            continue;
        // The part of the light that no other mirror stops on its way.
        const float part = (1.0 + cameraHidden) / (1.0 + cameraHidden + hidden(min(nDotL, 1.0), alpha));
        const float grazing = pow(1.0 - vDotH, 5.0);
        sum += float2(1.0 - grazing, grazing) * part;
    }
    table[id.xy] = float4(sum / kCount, 0.0, 1.0);
}
