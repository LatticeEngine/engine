// Reads the shadows of the lights (ADR-0024, section 6).
#ifndef LATTICE_SHADOWS_HLSLI
#define LATTICE_SHADOWS_HLSLI

#include "ShadowMaps.hlsli"

// The engine puts empty ones there when no light has shadows.
Texture2D<float>                   LatticeShadowPool  : register(t8);     // the depths seen by the lights: 1 is the closest
StructuredBuffer<uint>             LatticeShadowTable : register(t9);     // where each page is in the pool
StructuredBuffer<LatticeShadowMap> LatticeShadowMaps  : register(t10);
StructuredBuffer<uint>             LatticeShadowCounters : register(t11);  // LATTICE_SHADOW_COARSER is the only one read here

// A point to light, and what its surface faces.
struct LatticeReceiver
{
    float3 position;
    float3 normal;      // of the mesh
    float3 toLight;     // of length 1
    float  nDotL;       // above 0
};

// Whether the light reaches a point at this place, in pages, and at this depth. The page must have been given.
float latticeIsLit(uint entry, float2 place, float depth)
{
    const uint2 page = uint2(entry & 0xFF, (entry >> 8) & 0xFF);
    const uint2 texel = page * uint(LATTICE_PAGE_TEXELS) + uint2(frac(place) * LATTICE_PAGE_TEXELS);
    return LatticeShadowPool.Load(int3(texel, 0)) <= depth ? 1.0 : 0.0;
}

// The place in the pool of the page around a place in a level; 0 if it was not given.
uint latticeEntryAt(LatticeShadowMap map, uint level, float2 place)
{
    return latticeIsInLevel(map, level, place) ? LatticeShadowTable[latticePageIndex(map, level, uint2(place))] : 0;
}

// How far to move a point along its normal: see latticeShadowInLevel. axis is the one of the map.
float latticeShift(float3 position, float3 normal, float3 axis, float texel)
{
    const float facing = dot(normal, axis);
    const float3 size = abs(position);
    return texel * (0.75 * sqrt(saturate(1.0 - facing * facing)) + 0.1) + 1e-6 * max(max(size.x, size.y), size.z);
}

// Reads the shadow of a point in one level of a map. clip is its place in the clip space of the map. false if its page was
// not given.
//
// Each texel holds one depth for a small square. On a surface that leans, the real one changes over this
// square: the point would be behind its own surface, one stripe out of two. It is moved a little towards the light.
bool latticeShadowInLevel(LatticeShadowMap map, uint level, LatticeReceiver receiver, float4 clip, out float lit)
{
    lit = 1.0;
    const float2 place = latticePlaceInLevel(map, level, clip);
    const uint entry = latticeEntryAt(map, level, place);
    if (entry == 0)
        return false;

    // From the middle of a texel to its corner, 0.71 texel, the depth changes by 0.71 tan(angle), where angle is between the
    // surface and the plane of the map: moving along the normal by 0.71 sin(angle) makes up for it, and never moves
    // by more than a texel. The rest is for rounding, which grows far from the origin of the world.
    const bool isLocal = map.levelCount > 1;
    const float3 axis = isLocal ? map.viewProjection[3].xyz : receiver.toLight;    // of length 1
    const float shift = latticeShift(receiver.position, receiver.normal, axis, map.pageWidth * clip.w / LATTICE_PAGE_TEXELS * float(1u << level));

    float4 moved = mul(map.viewProjection, float4(receiver.position + receiver.normal * shift, 1.0));
    float2 movedPlace = latticePlaceInLevel(map, level, moved);
    uint movedEntry = moved.w > 0.0 ? latticeEntryAt(map, level, movedPlace) : 0;
    if (movedEntry == 0)
    {
        // It went into a page that nobody asked for. Moved straight towards the light, it stays in its own, at the same
        // height above its surface.
        moved = mul(map.viewProjection, float4(receiver.position + receiver.toLight * (shift / max(receiver.nDotL, 0.01)), 1.0));
        if (moved.w <= 0.0)
            return true;    // against the light
        movedPlace = place;
        movedEntry = entry;
    }
    // Depths that differ by the last bits are the same. Those of a directional light are spread from 0 to 1, those of
    // the others are very small far from the light.
    const float depth = moved.z / moved.w;
    lit = latticeIsLit(movedEntry, movedPlace, depth + (isLocal ? depth * 1e-6 + 1e-9 : 5e-7));
    return true;
}

// The size of the pixel that shows a point, in metres.
float latticePixelSizeAt(float3 position)
{
    return latticePixelSize * mul(latticeStillViewProjection, float4(position, 1.0)).w;
}

// --- Soft edges: the light is a disc, and the point sees a part of it. ---

// What a soft edge needs to know about the light and the maps it reads.
struct LatticeSource
{
    float3 position;    // of a point light or of a spot
    float  size;        // LatticeDirectionalLight::sourceSize or LatticeLocalLight::sourceRadius
    float  distance;    // from the point to light; 0 for a directional light
    uint   firstMap;
    bool   isPoint;     // 6 maps
    float  radius;      // of the largest disc, in metres, around the point
    float  texel;       // of the fine level, in metres, at the point
    uint   levels[2];   // the fine one, whose texels have the size of a pixel, then one where the largest disc fits
    float  axisDistance;    // from the light to the point, along the axis of its map; 0 for a directional light
    float  shifts[2];   // for a directional light, how far to move the point along its normal in each of them: see latticeShadowInLevel.
                        // For the others, the same for a point 1 metre away along the axis
};

// The disc around a receiver, in one level of a map. Its points are given by their place along side and other, in metres:
// their place in the map is a sum, instead of a matrix and a map to read for each one.
struct LatticeDisc
{
    float4 clip;        // of the receiver, in the clip space of the map
    float4 clipSide;    // for each metre along side
    float4 clipOther;
    float  pages;       // the side of the level
    uint   firstPage;   // the place of the level in the page table
    float  metres;      // directional light: how many there are in a unit of depth
    float2 depths;      // the others: the depth is depths.x + depths.y / w
    float2 slope;       // how the plane of the surface goes away from the light along side and other: a depth, or metres
    float  shift;       // how far to move the plane towards the light: a depth, or metres 1 metre away from the light
};

LatticeDisc latticeDisc(LatticeSource source, LatticeReceiver receiver, float3 side, float3 other, uint which, uint face)
{
    const bool isSun = source.distance == 0.0;
    const LatticeShadowMap map = LatticeShadowMaps[source.firstMap + (isSun ? source.levels[which] : face)];
    const uint level = isSun ? 0 : source.levels[which];
    LatticeDisc disc;
    disc.clip = mul(map.viewProjection, float4(receiver.position, 1.0));
    disc.clipSide = mul(map.viewProjection, float4(side, 0.0));
    disc.clipOther = mul(map.viewProjection, float4(other, 0.0));
    disc.pages = float(latticePagesAt(map, level));
    disc.firstPage = latticePageIndex(map, level, uint2(0, 0));
    disc.slope = float2(dot(receiver.normal, side), dot(receiver.normal, other));
    disc.metres = 0.0;
    disc.depths = 0.0;
    disc.shift = source.shifts[which];
    if (isSun)
    {
        const float unit = length(map.viewProjection[2].xyz);
        const float leaning = unit / max(receiver.nDotL, 1e-3);
        disc.metres = 1.0 / unit;
        disc.slope *= -leaning;
        disc.shift *= leaning;
    }
    else
    {
        disc.depths.x = dot(map.viewProjection[2].xyz, map.viewProjection[3].xyz);
        disc.depths.y = map.viewProjection[2].w - disc.depths.x * map.viewProjection[3].w;
    }
    return disc;
}

// Looks from the light at a point of the surface next to the receiver, taken for a plane. false if its page is not
// there. blocked tells whether something hides it; height is then how far this is above the receiver, along the way
// to the light.
bool latticeLookBeside(LatticeSource source, LatticeReceiver receiver, float3 side, float3 other, uint which, LatticeDisc disc, float2 offset,
    out bool blocked, out float height)
{
    blocked = false;
    height = 0.0;
    float4 clip = disc.clip + disc.clipSide * offset.x + disc.clipOther * offset.y;
    if (source.isPoint && any(abs(clip.xy) > clip.w))
    {
        // It goes through another face of the cube.
        disc = latticeDisc(source, receiver, side, other, which, latticeCubeFace(receiver.position - source.position + side * offset.x + other * offset.y));
        clip = disc.clip + disc.clipSide * offset.x + disc.clipOther * offset.y;
    }

    // 1. The depth of the plane.
    float depth;
    if (source.distance == 0.0)
    {
        depth = clip.z + dot(disc.slope, offset) + disc.shift + 5e-7;
    }
    else
    {
        const float under = -receiver.nDotL * source.distance;      // the light is above the plane
        const float down = under + dot(disc.slope, offset);
        if (clip.w <= 0.0 || down >= -1e-6)
            return true;    // beside the light, or above the horizon
        // Further from the light than the receiver, the texels are larger: the shift grows with the distance.
        const float along = (under + disc.shift * max(clip.w * under / down, source.axisDistance)) / down;
        if (along <= 0.0)
            return true;
        depth = disc.depths.x + disc.depths.y / (along * clip.w);
        depth += depth * 1e-6 + 1e-9;
    }

    // 2. What the light sees there.
    const float2 place = float2(clip.x + clip.w, clip.w - clip.y) * (0.5 * disc.pages / clip.w);
    if (any(place < 0.0) || any(place >= disc.pages))
        return false;
    const uint2 page = uint2(place);
    const uint entry = LatticeShadowTable[disc.firstPage + page.y * uint(disc.pages) + page.x];
    if (entry == 0)
        return false;
    const uint2 texel = uint2(entry & 0xFF, (entry >> 8) & 0xFF) * uint(LATTICE_PAGE_TEXELS) + uint2(frac(place) * LATTICE_PAGE_TEXELS);
    const float stored = LatticeShadowPool.Load(int3(texel, 0));
    if (stored <= 0.0 || stored <= depth)
        return true;    // nothing there, or the surface itself

    blocked = true;
    height = source.distance == 0.0 ? (stored - disc.clip.z) * disc.metres
        : source.distance * (1.0 - disc.depths.y / ((stored - disc.depths.x) * clip.w));
    return true;
}

// How much of the light reaches the receiver. hard is the answer for a light without a size.
float latticeSoftShadow(LatticeSource source, LatticeReceiver receiver, float hard, float2 pixel)
{
    if (source.radius < 0.5 * source.texel)
        return hard;
    float3 side;
    float3 other;
    latticeAxes(receiver.toLight, side, other);
    const float2 seed = pixel + 5.588238 * float(latticeShadowTurn);
    const float turn = latticeNoise(seed) * 6.2831853;
    const float spread = latticeNoise(seed.yx + 41.0);  // where each sample is in its ring: the rings cover the whole disc

    // 1. How far what hides the light is: the point itself, then 8 around it.
    static const uint kSearches = 8;
    static const float kGoldenAngle = 2.3999632;    // each sample turns by it: they never line up
    float sum = 0.0;
    float count = 0.0;
    uint i;
    bool blocked;
    float height;
    const uint face = source.isPoint ? latticeCubeFace(receiver.position - source.position) : 0;
    const LatticeDisc fine = latticeDisc(source, receiver, side, other, 0, face);
    const LatticeDisc wide = latticeDisc(source, receiver, side, other, 1, face);
    latticeLookBeside(source, receiver, side, other, 0, fine, 0.0, blocked, height);
    if (blocked && height > 0.0)
    {
        sum = height;
        count = 1.0;
    }
    for (i = 0; i < kSearches; ++i)
    {
        const float angle = turn + kGoldenAngle * float(i);
        const float away = source.radius * sqrt((float(i) + spread) / float(kSearches));
        latticeLookBeside(source, receiver, side, other, 1, wide, float2(cos(angle), sin(angle)) * away, blocked, height);
        if (blocked && height > 0.0)
        {
            sum += height;
            count += 1.0;
        }
    }
    if (count == 0.0)
        return hard;

    // 2. How wide the edge is here: the disc of the light, seen from the point through what hides it.
    height = sum / count;
    const float radius = min(source.radius, source.size * height / (source.distance == 0.0 ? 1.0 : max(source.distance - height, 1e-3 * source.distance)));
    if (radius < 0.5 * source.texel)
        return hard;

    // 3. Which part of this disc is hidden.
    const bool isFine = radius <= LATTICE_FILTER_TEXELS * source.texel;
    float lit = 0.0;
    float total = 0.0;
    for (i = 0; i < latticeShadowSamples; ++i)
    {
        const float angle = turn + kGoldenAngle * float(i);
        const float away = radius * sqrt((float(i) + spread) / float(latticeShadowSamples));
        const float2 offset = float2(cos(angle), sin(angle)) * away;
        bool found = false;
        if (isFine)
            found = latticeLookBeside(source, receiver, side, other, 0, fine, offset, blocked, height);
        if (!found)
            found = latticeLookBeside(source, receiver, side, other, 1, wide, offset, blocked, height);
        if (found)
        {
            lit += blocked ? 0.0 : 1.0;
            total += 1.0;
        }
    }
    return total > 0.0 ? lit / total : hard;
}

// How much of a directional light reaches a point: 0 in the shadow, 1 in the light. normal is the one of the mesh, and
// pixel the place in the image.
float latticeSunShadow(LatticeDirectionalLight light, float3 position, float3 normal, float2 pixel)
{
    if (light.shadowMapCount == 0)
        return 1.0;
    LatticeReceiver receiver;
    receiver.position = position;
    receiver.normal = normal;
    receiver.toLight = light.toLight;
    receiver.nDotL = dot(normal, light.toLight);
    // The surface is its own shadow there, whatever its normal map says.
    if (receiver.nDotL <= 0.0)
        return 0.0;
    const float distance = length(position - latticeEye);
    if (distance >= latticeShadowDistance)
        return 1.0;

    // The page this pixel asked for: the same calculation as in LatticeShadowAsk.cs.hlsl. Its rounding can differ
    // between two levels: the finer one is tried as well, then the coarser ones. When room runs out, all is coarser.
    const uint coarser = LatticeShadowCounters[LATTICE_SHADOW_COARSER];
    const uint wanted = min(latticeWantedLevel(latticePixelSizeAt(position), LatticeShadowMaps[light.firstShadowMap].pageWidth, light.shadowMapCount) + coarser,
        light.shadowMapCount - 1);
    float lit = 1.0;
    bool found = false;
    int level = 0;
    for (uint i = 0; !found && i <= light.shadowMapCount - wanted; ++i)
    {
        level = i == 0 ? int(wanted) : i == 1 ? int(wanted) - 1 : int(wanted + i) - 1;
        if (level < 0)
            continue;
        const LatticeShadowMap map = LatticeShadowMaps[light.firstShadowMap + level];
        found = latticeShadowInLevel(map, 0, receiver, mul(map.viewProjection, float4(position, 1.0)), lit);
    }
    if (found && light.sourceSize > 0.0)
    {
        const LatticeShadowMap first = LatticeShadowMaps[light.firstShadowMap];
        LatticeSource source;
        source.position = 0.0;
        source.size = light.sourceSize;
        source.distance = 0.0;
        source.axisDistance = 0.0;
        source.firstMap = light.firstShadowMap;
        source.isPoint = false;
        source.radius = latticeSunRadius(first, light.sourceSize);
        source.levels[0] = uint(level);
        source.levels[1] = max(uint(level), min(latticeWideLevel(source.radius, first.pageWidth, light.shadowMapCount) + coarser, light.shadowMapCount - 1));
        const float firstTexel = first.pageWidth / LATTICE_PAGE_TEXELS;
        source.texel = firstTexel * float(1u << source.levels[0]);
        source.shifts[0] = latticeShift(position, normal, light.toLight, source.texel);
        source.shifts[1] = latticeShift(position, normal, light.toLight, firstTexel * float(1u << source.levels[1]));
        lit = latticeSoftShadow(source, receiver, lit, pixel);
    }

    // The shadows fade over the last tenth of the distance: no line on the ground where they stop.
    return lerp(lit, 1.0, saturate(distance / latticeShadowDistance * 10.0 - 9.0));
}

// The same for a point light or a spot.
float latticeLocalShadow(LatticeLocalLight light, float3 position, float3 normal, float2 pixel)
{
    if (light.shadowMapCount == 0)
        return 1.0;
    const float3 path = position - light.position;
    LatticeReceiver receiver;
    receiver.position = position;
    receiver.normal = normal;
    receiver.toLight = -path / max(length(path), 1e-4);
    receiver.nDotL = dot(normal, receiver.toLight);
    if (receiver.nDotL <= 0.0)
        return 0.0;

    // On the edge between two faces, rounding can make this pixel choose another one than in LatticeShadowAsk.cs.hlsl,
    // where nobody asked for a page: the face on the other side of the edge is then tried.
    const bool isPoint = light.shadowMapCount > 1;
    const uint face = isPoint ? latticeCubeFace(path) : 0;
    const float pixelSize = latticePixelSizeAt(position);
    const uint coarser = LatticeShadowCounters[LATTICE_SHADOW_COARSER];     // as in latticeSunShadow
    LatticeSource source = (LatticeSource)0;
    source.position = light.position;
    source.size = light.sourceRadius;
    source.distance = max(length(path), 1e-4);
    source.firstMap = light.firstShadowMap;
    source.isPoint = isPoint;
    source.radius = latticeLocalRadius(light.sourceRadius);
    float lit = 1.0;
    bool found = false;
    for (uint side = 0; !found && side < (isPoint ? 3 : 1); ++side)
    {
        // The faces of the two other axes, on the side of the point.
        const uint axis = (face / 2 + side) % 3;
        const LatticeShadowMap map = LatticeShadowMaps[light.firstShadowMap + (isPoint ? axis * 2 + (path[axis] >= 0.0 ? 0 : 1) : 0)];
        float4 clip = mul(map.viewProjection, float4(position, 1.0));
        if (clip.w <= 0.0 || any(abs(clip.xy) > clip.w * 1.0001))
            continue;
        clip.xy = clamp(clip.xy, -clip.w * 0.999999, clip.w * 0.999999);
        const uint wanted = min(latticeWantedLevel(pixelSize, map.pageWidth * clip.w, map.levelCount) + coarser, map.levelCount - 1);
        for (uint i = 0; !found && i <= map.levelCount - wanted; ++i)
        {
            const int level = i == 0 ? int(wanted) : i == 1 ? int(wanted) - 1 : int(wanted + i) - 1;
            if (level >= 0)
                found = latticeShadowInLevel(map, uint(level), receiver, clip, lit);
            if (found && light.sourceRadius > 0.0)
            {
                const float firstTexel = map.pageWidth * clip.w / LATTICE_PAGE_TEXELS;
                source.levels[0] = uint(level);
                source.levels[1] = max(uint(level), min(latticeWideLevel(source.radius, map.pageWidth * clip.w, map.levelCount) + coarser, map.levelCount - 1));
                source.texel = firstTexel * float(1u << source.levels[0]);
                // A sample can be on another face, which sees the surface at any angle: the shift is the one of the worst.
                source.axisDistance = clip.w;
                source.shifts[0] = latticeShift(position, normal, 0.0, source.texel) / clip.w;
                source.shifts[1] = latticeShift(position, normal, 0.0, firstTexel * float(1u << source.levels[1])) / clip.w;
            }
        }
    }
    return found && light.sourceRadius > 0.0 ? latticeSoftShadow(source, receiver, lit, pixel) : lit;
}

#endif
