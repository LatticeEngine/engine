// Which pages an object touches (ADR-0024, section 4). LatticeShadowChoose and LatticeShadowForget must agree: a page
// where an object was drawn is drawn again when it leaves.
#ifndef LATTICE_SHADOW_OBJECTS_HLSLI
#define LATTICE_SHADOW_OBJECTS_HLSLI
#include "ShadowMaps.hlsli"

// Whether the sphere around an object, center and radius, reaches a page. The box alone would also give the pages of its
// corners, where a round object is not. x and y are the rows of the map, from 0 to w over the page.
bool reaches(float4 x, float4 y, float4 w, float4 center, float radius)
{
    const float4 rows[4] = { x, w - x, y, w - y };
    bool inside = true;
    for (uint i = 0; i < 4; ++i)
        inside = inside && dot(rows[i], center) >= -radius * length(rows[i].xyz);
    return inside;
}

// From the world to a page, times w: x and y from 0 to 1, from its top left corner.
void pageRows(LatticeShadowMap map, uint side, uint2 page, out float4 x, out float4 y)
{
    const float4 w = map.viewProjection[3];
    x = (map.viewProjection[0] + w) * (0.5 * side) - w * float(page.x);
    y = (w - map.viewProjection[1]) * (0.5 * side) - w * float(page.y);
}

// The rectangle around a box, in fractions of the map. false if the map does not see it.
bool rectangleAround(LatticeShadowMap map, float3 boxMin, float3 boxMax, out float2 low, out float2 high)
{
    low = 1e30;
    high = -1e30;
    float nearest = 1e30;           // the smallest w: 0 or less is beside the light, or behind it
    uint outside = 63;              // the sides of the view that have all the corners beyond them
    for (uint i = 0; i < 8; ++i)
    {
        const float3 corner = float3(i & 1 ? boxMax.x : boxMin.x, i & 2 ? boxMax.y : boxMin.y, i & 4 ? boxMax.z : boxMin.z);
        const float4 clip = mul(map.viewProjection, float4(corner, 1.0));
        outside &= (clip.x < -clip.w ? 1 : 0) | (clip.x > clip.w ? 2 : 0) | (clip.y < -clip.w ? 4 : 0) | (clip.y > clip.w ? 8 : 0)
            | (clip.z < 0.0 ? 16 : 0) | (clip.z > clip.w ? 32 : 0);
        nearest = min(nearest, clip.w);
        const float2 place = float2(clip.x + clip.w, clip.w - clip.y) * (0.5 / max(clip.w, 1e-6));
        low = min(low, place);
        high = max(high, place);
    }
    if (nearest <= 1e-6)            // it goes around the light: it can be anywhere
    {
        low = 0.0;
        high = 1.0;
    }
    // A little larger than exact: rounding must not lose a page.
    low = saturate(low - 2e-5);
    high = saturate(high + 2e-5);
    return outside == 0;
}

// The radius of a sphere for reaches(), a little larger as well.
float safeRadius(float3 center, float radius)
{
    const float3 size = abs(center);
    return radius * 1.0001 + 1e-6 * max(max(size.x, size.y), size.z);
}

#endif
