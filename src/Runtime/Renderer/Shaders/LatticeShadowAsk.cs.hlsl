// Each pixel asks for the pages of the shadow maps it will read (ADR-0024, section 4).
#include "ShadowMaps.hlsli"

cbuffer Settings : register(b0)
{
    float4x4 clipToWorld;
    float3   eye;
    float    distance;      // from the eye: no shadow of a directional light beyond
    uint2    size;          // of the depth, in pixels
    float    pixelSize;     // in metres, 1 metre in front of the camera
    uint     clipmapCount;
    uint     levelCount;    // of each clipmap. Their maps follow each other, from the finest
    uint     lightCount;    // points and spots
    uint2    padding;
    float4   sourceSizes;   // of the light of each clipmap: its radius seen from 1 metre
};
Texture2D<float>                     depth  : register(t0);
StructuredBuffer<LatticeShadowMap>   maps   : register(t1);
StructuredBuffer<LatticeShadowLight> lights : register(t2);
RWStructuredBuffer<uint>             table  : register(u0);

// The 8 x 8 pixels work together: they first find which lights can reach one of them.
static const uint kMaxLights = 512;
groupshared float4 positions[64];       // w: the size of the pixel there, in metres; 0 for the background
groupshared float3 boxMin;
groupshared float3 boxMax;
groupshared uint   nearLights[kMaxLights];
groupshared uint   nearCount;

void ask(uint page)
{
    // Many pixels ask for the same page: it is only written once or so.
    if (table[page] != LATTICE_PAGE_ASKED)
        table[page] = LATTICE_PAGE_ASKED;
}

void askSunLevel(uint level, float3 position)
{
    const float2 place = latticePlaceInLevel(maps[level], 0, mul(maps[level].viewProjection, float4(position, 1.0)));
    if (latticeIsInLevel(maps[level], 0, place))
        ask(latticePageIndex(maps[level], 0, uint2(place)));
}

// The coarsest level whose texels are not larger than the pixel, or the first one that reaches the point.
uint sunLevel(uint first, float3 position, float footprint)
{
    const uint last = first + levelCount - 1;
    uint level = first + latticeWantedLevel(footprint, maps[first].pageWidth, levelCount);
    for (; level < last; ++level)
        if (latticeIsInLevel(maps[level], 0, latticePlaceInLevel(maps[level], 0, mul(maps[level].viewProjection, float4(position, 1.0)))))
            break;
    return level;
}

void askSun(uint first, float3 position, float footprint)
{
    askSunLevel(sunLevel(first, position, footprint), position);
    askSunLevel(first + levelCount - 1, position);  // always there, for a page that has no place
}

// A soft edge also reads the pages around: a pixel asks for the one of a random point of its disc, and its neighbours for
// the others. disc is this point, for a disc of radius 1.
void askSoftSun(uint first, float sourceSize, float3 position, float footprint, float2 disc)
{
    if (sourceSize <= 0.0)
        return;
    const uint level = sunLevel(first, position, footprint);
    float3 side;
    float3 other;
    latticeAxes(normalize(maps[first].viewProjection[2].xyz), side, other);
    const float3 offset = side * disc.x + other * disc.y;
    const float radius = latticeSunRadius(maps[first], sourceSize);
    const uint wide = max(level, first + latticeWideLevel(radius, maps[first].pageWidth, levelCount));
    askSunLevel(level, position + offset * min(radius, LATTICE_FILTER_TEXELS / LATTICE_PAGE_TEXELS * maps[level].pageWidth));
    askSunLevel(wide, position);
    askSunLevel(wide, position + offset * radius);
}

void askLocalLevel(LatticeShadowLight light, uint level, float3 path)
{
    const LatticeShadowMap map = maps[light.firstMap + (light.mapCount > 1 ? latticeCubeFace(path) : 0)];
    const float2 place = latticePlaceInLevel(map, level, mul(map.viewProjection, float4(light.position + path, 1.0)));
    if (latticeIsInLevel(map, level, place))
        ask(latticePageIndex(map, level, uint2(place)));
    ask(latticePageIndex(map, map.levelCount - 1, uint2(0, 0)));    // the whole map in one page
}

// The map of light around path, from the light to a point, and the width there of its finest pages, in metres. 0 if the
// light does not reach the point.
float reachedPageWidth(LatticeShadowLight light, float3 path)
{
    const float away = length(path);
    if (away >= light.range || dot(path, light.direction) < light.cosOuter * away)
        return 0.0;
    const LatticeShadowMap map = maps[light.firstMap + (light.mapCount > 1 ? latticeCubeFace(path) : 0)];
    return map.pageWidth * max(dot(map.viewProjection[3], float4(light.position + path, 1.0)), 0.0);
}

void askLight(LatticeShadowLight light, float3 position, float footprint)
{
    const float3 path = position - light.position;
    const float firstPageWidth = reachedPageWidth(light, path);
    if (firstPageWidth <= 0.0)
        return;
    const LatticeShadowMap map = maps[light.firstMap + (light.mapCount > 1 ? latticeCubeFace(path) : 0)];
    float4 clip = mul(map.viewProjection, float4(position, 1.0));
    clip.xy = clamp(clip.xy, -clip.w * 0.999999, clip.w * 0.999999);    // on the edge, rounding can leave the map
    const uint wanted = latticeWantedLevel(footprint, firstPageWidth, map.levelCount);
    const float2 place = latticePlaceInLevel(map, wanted, clip);
    if (latticeIsInLevel(map, wanted, place))
        ask(latticePageIndex(map, wanted, uint2(place)));
    ask(latticePageIndex(map, map.levelCount - 1, uint2(0, 0)));
}

void askSoftLight(LatticeShadowLight light, float3 position, float footprint, float2 disc)
{
    const float3 path = position - light.position;
    const float firstPageWidth = reachedPageWidth(light, path);
    if (firstPageWidth <= 0.0 || light.sourceRadius <= 0.0)
        return;
    float3 side;
    float3 other;
    latticeAxes(normalize(path), side, other);
    const float3 offset = side * disc.x + other * disc.y;
    const float radius = latticeLocalRadius(light.sourceRadius);
    const uint levels = maps[light.firstMap].levelCount;
    const uint wanted = latticeWantedLevel(footprint, firstPageWidth, levels);
    const uint wide = max(wanted, latticeWideLevel(radius, firstPageWidth, levels));
    askLocalLevel(light, wanted, path + offset * min(radius, LATTICE_FILTER_TEXELS / LATTICE_PAGE_TEXELS * firstPageWidth * float(1u << wanted)));
    askLocalLevel(light, wide, path);
    askLocalLevel(light, wide, path + offset * radius);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint index : SV_GroupIndex)
{
    // 1. Where this pixel is.
    float4 position = 0.0;
    const float z = all(id.xy < size) ? depth.Load(int3(id.xy, 0)) : 0.0;
    if (z != 0.0)       // 0 is the background
    {
        const float2 uv = (float2(id.xy) + 0.5) / float2(size);
        const float4 unprojected = mul(clipToWorld, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, z, 1.0));
        position = float4(unprojected.xyz, pixelSize) / unprojected.w;     // 1 / w is the distance in front of the camera
    }
    positions[index] = position;
    GroupMemoryBarrierWithGroupSync();

    // 2. The box around the group.
    uint i;
    if (index == 0)
    {
        boxMin = 1e30;
        boxMax = -1e30;
        nearCount = 0;
        for (i = 0; i < 64; ++i)
        {
            if (positions[i].w != 0.0)
            {
                boxMin = min(boxMin, positions[i].xyz);
                boxMax = max(boxMax, positions[i].xyz);
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();

    // 3. The lights that can reach it: each pixel tests a part of them.
    if (boxMin.x <= boxMax.x)
    {
        for (i = index; i < min(lightCount, kMaxLights); i += 64)
        {
            const float3 path = lights[i].position - clamp(lights[i].position, boxMin, boxMax);
            if (dot(path, path) < lights[i].range * lights[i].range)
            {
                uint place;
                InterlockedAdd(nearCount, 1, place);
                nearLights[place] = i;
            }
        }
    }
    GroupMemoryBarrierWithGroupSync();

    // 4. The pages of this pixel.
    if (position.w != 0.0)
    {
        if (length(position.xyz - eye) <= distance)
            for (i = 0; i < clipmapCount; ++i)
                askSun(i * levelCount, position.xyz, position.w);
        for (i = 0; i < nearCount; ++i)
            askLight(lights[nearLights[i]], position.xyz, position.w);
    }

    // 5. Those around, for the soft edges. A page covers many pixels: one out of four is enough. The first 16 threads do it
    // for all: a GPU runs neighbours together, and would wait for one busy thread among idle ones.
    if (index >= 16)
        return;
    const uint2 pixel = uint2(index & 3, index >> 2) * 2;
    const float4 there = positions[pixel.y * 8 + pixel.x];
    if (there.w == 0.0)
        return;
    const float2 place = float2(id.xy / 8 * 8 + pixel);
    const float turn = latticeNoise(place) * 6.2831853;
    const float2 disc = float2(cos(turn), sin(turn)) * sqrt(latticeNoise(place.yx + 41.0));
    if (length(there.xyz - eye) <= distance)
        for (i = 0; i < clipmapCount; ++i)
            askSoftSun(i * levelCount, sourceSizes[i], there.xyz, there.w, disc);
    for (i = 0; i < nearCount; ++i)
        askSoftLight(lights[nearLights[i]], there.xyz, there.w, disc);
}
