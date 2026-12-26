// What a surface reflects of the other objects, found in the image before (ADR-0025, section 5). SurfaceBefore.hlsli and
// Lighting.hlsli come before, and LatticeSkySampler.
#ifndef LATTICE_SCREEN_REFLECTIONS_HLSLI
#define LATTICE_SCREEN_REFLECTIONS_HLSLI

Texture2D<float>  LatticeDepthPyramid : register(t15);   // of this image, 1 is the closest
Texture2D<float4> LatticeImagePyramid : register(t16);   // the image before, from half its size
Texture2D<float2> LatticeMotion       : register(t17);   // where a pixel was in the image before, minus where it is

// The distance in front of the camera, in metres, of a depth above 0.
float latticeDistance(float depth)
{
    return latticeDepthToDistance.y / (depth - latticeDepthToDistance.x);
}

// Follows a ray from a point of the surface, in a direction of length 1. In rgb, the light it finds; in a, how much to
// trust it: 0 if there is nothing. After Yasin Uludag, "Hi-Z Screen-Space Cone-Traced Reflections" (GPU Pro 5, 2014):
// a level of the pyramid tells the closest depth of a whole square of pixels, so a ray in front of it jumps over them all.
float4 latticeScreenReflection(float3 worldPosition, float3 meshNormal, float3 toCamera, float3 direction, float roughness)
{
    const float4 nothing = float4(0.0, 0.0, 0.0, 0.0);
    // A ray that comes back towards the camera would find the side of the objects that the image does not show.
    const float back = dot(direction, toCamera);
    if (latticeReflectionSteps == 0 || roughness >= latticeMaxReflectionRoughness || back >= 0.75 || dot(direction, meshNormal) <= 0.0)
        return nothing;

    // One pixel above the surface, or the ray could find it at once.
    const float pixelSize = distance(latticeEye, worldPosition) * latticePixelSize;
    const float4 start = float4(worldPosition + meshNormal * pixelSize, 1.0);
    const float4 from = mul(latticeViewProjection, start);
    const float4 along = mul(latticeViewProjection, float4(direction, 0.0));
    if (from.w <= 0.0)
        return nothing;

    // A line of the world is a line on the screen, and its depth is regular too: from now on, x and y are in pixels, z is
    // the depth, and way goes one pixel further on its longest side.
    const float2 toPixels = latticeSceneSize * float2(0.5, -0.5);
    const float3 place = from.xyz / from.w;
    const float3 origin = float3(place.xy * toPixels + latticeSceneSize * 0.5, place.z);
    float3 way = along.xyz - place * along.w;
    way.xy *= toPixels;
    const float longest = max(abs(way.x), abs(way.y));
    if (longest < 1e-4)
        return nothing;   // it stays on one pixel
    way /= longest;
    const float2 side = float2(way.x < 0.0 ? -1.0 : 1.0, way.y < 0.0 ? -1.0 : 1.0);
    way.xy = side * max(abs(way.xy), 1e-6);
    const float2 inverse = 1.0 / way.xy;

    // Where it leaves the image, or goes past the farthest or the closest depth.
    const float2 borders = ((side * 0.5 + 0.5) * latticeSceneSize - origin.xy) * inverse;
    float end = min(borders.x, borders.y);
    if (way.z != 0.0)
        end = min(end, ((way.z < 0.0 ? 0.0 : 1.0) - origin.z) / way.z);

    // The next pixel, without looking at this one.
    const float2 ahead = side * 0.5 + 0.5;
    const float2 first = (floor(origin.xy) + ahead - origin.xy) * inverse;
    float gone = min(first.x, first.y);
    int level = 0;
    for (uint i = 0; i < latticeReflectionSteps; ++i)
    {
        if (level < 0 || gone >= end)
            break;
        const float3 now = origin + way * gone;
        // A little further: it is often right between two pixels.
        const int2 cell = int2(now.xy + side * 0.01) >> level;
        // With an odd size, the last pixel of a level covers three.
        const int2 last = max(int2(latticeSceneSize) >> level, 1) - 1;
        const float closest = LatticeDepthPyramid.Load(int3(clamp(cell, int2(0, 0), last), level));
        if (now.z <= closest)
        {
            --level;   // something may be in front of it: look closer
            continue;
        }
        const float2 leaves = ((cell + ahead) * float(1u << uint(level)) - origin.xy) * inverse;
        const float leaving = min(leaves.x, leaves.y);
        const float reaching = way.z < 0.0 ? (closest - origin.z) / way.z : 1e30;
        if (reaching < leaving)
        {
            gone = max(gone, reaching);
            --level;
        }
        else
        {
            gone = max(gone, leaving);
            level = min(level + 1, int(latticeDepthLevels) - 1);
        }
    }
    if (level >= 0 || gone >= end)
        return nothing;

    const float3 hit = origin + way * gone;
    const int2 pixel = clamp(int2(hit.xy + side * 0.01), int2(0, 0), int2(latticeSceneSize) - 1);
    const float depth = LatticeDepthPyramid.Load(int3(pixel, 0));
    if (depth <= 0.0)
        return nothing;
    // Further than this behind what is seen there, it goes behind the object. The depth changes a lot from one pixel to
    // the next on a surface seen from the side, more so when it is far.
    const float behind = max(latticeDistance(hit.z) - latticeDistance(depth), 0.0) / (0.05 + 0.02 * latticeDistance(depth));

    // Where the point was in the image before, which has no jitter.
    const float4 still = mul(latticeStillViewProjection, start);
    const float2 uv = hit.xy / latticeSceneSize + (still.xy / still.w - place.xy) * float2(0.5, -0.5);
    const float2 previous = uv + LatticeMotion.Load(int3(pixel, 0));
    const float2 inside = min(min(uv, 1.0 - uv), min(previous, 1.0 - previous));

    // Nothing appears at once.
    const float trust = smoothstep(0.0, 0.1, min(inside.x, inside.y))
        * (1.0 - smoothstep(0.25, 0.75, back))
        * (1.0 - smoothstep(0.7, 1.0, roughness / latticeMaxReflectionRoughness))
        * (1.0 - smoothstep(0.5, 1.0, behind));
    if (trust <= 0.0)
        return nothing;

    // How far it went, from the longest side on the screen, then the size of the spot that the tiny mirrors light there:
    // half of them lean by less than alpha, which turns the ray twice as much.
    const float2 end2 = (hit.xy - latticeSceneSize * 0.5) / toPixels;
    const float length = abs(way.x) > abs(way.y)
        ? (end2.x * from.w - from.x) / (along.x - end2.x * along.w)
        : (end2.y * from.w - from.y) / (along.y - end2.y * along.w);
    const float radius = 2.0 * roughness * roughness * max(length, 0.0) / (latticeDistance(hit.z) * latticePixelSize);
    uint width, height, levels;
    LatticeImagePyramid.GetDimensions(0, width, height, levels);
    const float blur = clamp(log2(max(radius * height / latticeSceneSize.y, 1.0)), 0.0, levels - 1.0);
    return float4(LatticeImagePyramid.SampleLevel(LatticeSkySampler, previous, blur).rgb * latticeReflectionExposure, trust);
}

#endif
