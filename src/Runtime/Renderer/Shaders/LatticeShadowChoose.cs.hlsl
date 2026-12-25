// Lists what to draw into the pages of the shadow maps: for each object and each map, one draw, with one instance
// per page to draw that the object can touch, in every level (ADR-0024, section 4). The other pages are kept as they are.
#include "ShadowMaps.hlsli"
#include "ShadowObjects.hlsli"

cbuffer Settings : register(b0)
{
    uint objectCount;
    uint mapCount;
    uint maxInstances;
};
StructuredBuffer<LatticeShadowObject> objects : register(t0);
StructuredBuffer<LatticeShadowMap>    maps    : register(t1);
StructuredBuffer<uint>         table   : register(t2);

struct DrawIndexedArguments     // rhi::DrawIndexedArguments
{
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int  baseVertex;
    uint firstInstance;
};
RWStructuredBuffer<LatticeShadowInstance>       instances : register(u0);
RWStructuredBuffer<DrawIndexedArguments> draws     : register(u1);
RWStructuredBuffer<uint>                 counts    : register(u2);  // the instances, those lost, then the draws of each block

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= objectCount || id.y >= mapCount)
        return;
    const LatticeShadowObject object = objects[id.x];
    const LatticeShadowMap map = maps[id.y];

    float2 low;
    float2 high;
    if (!rectangleAround(map, object.boxMin, object.boxMax, low, high))
        return;
    const float4 center = float4((object.boxMin + object.boxMax) * 0.5, 1.0);
    const float radius = safeRadius(center.xyz, object.radius);
    const float4 toW = map.viewProjection[3];
    float4 toX;
    float4 toY;

    // Counted before they are written: the instances of a draw follow each other.
    uint count = 0;
    uint level;
    uint2 page;
    for (level = 0; level < map.levelCount; ++level)
    {
        const uint side = latticePagesAt(map, level);
        const uint2 first = min(uint2(low * side), side - 1);
        const uint2 last = min(uint2(high * side), side - 1);
        for (page.y = first.y; page.y <= last.y; ++page.y)
            for (page.x = first.x; page.x <= last.x; ++page.x)
            {
                if ((table[latticePageIndex(map, level, page)] & LATTICE_PAGE_TO_DRAW) == 0)
                    continue;
                pageRows(map, side, page, toX, toY);
                if (reaches(toX, toY, toW, center, radius))
                    ++count;
            }
    }
    if (count == 0)
        return;

    uint firstInstance;
    InterlockedAdd(counts[0], count, firstInstance);
    const uint kept = min(count, maxInstances - min(firstInstance, maxInstances));
    if (kept < count)
        InterlockedAdd(counts[1], count - kept);
    if (kept == 0)
        return;
    uint draw;
    InterlockedAdd(counts[2 + object.block], 1, draw);
    if (draw >= object.maxDraws)
    {
        InterlockedAdd(counts[1], kept);
        return;
    }

    DrawIndexedArguments arguments;
    arguments.indexCount = object.indexCount;
    arguments.instanceCount = kept;
    arguments.firstIndex = object.firstIndex;
    arguments.baseVertex = object.baseVertex;
    arguments.firstInstance = firstInstance;
    draws[object.firstDraw + draw] = arguments;

    uint written = 0;
    for (level = 0; level < map.levelCount; ++level)
    {
        const uint side = latticePagesAt(map, level);
        const uint2 first = min(uint2(low * side), side - 1);
        const uint2 last = min(uint2(high * side), side - 1);
        for (page.y = first.y; page.y <= last.y; ++page.y)
        {
            for (page.x = first.x; page.x <= last.x; ++page.x)
            {
                const uint entry = table[latticePageIndex(map, level, page)];
                if (written >= kept || (entry & LATTICE_PAGE_TO_DRAW) == 0)
                    continue;
                pageRows(map, side, page, toX, toY);
                if (!reaches(toX, toY, toW, center, radius))
                    continue;
                LatticeShadowInstance instance;
                instance.toX = mul(toX, object.world);
                instance.toY = mul(toY, object.world);
                instance.toZ = mul(map.viewProjection[2], object.world);
                instance.toW = mul(toW, object.world);
                instance.place = entry;
                instance.padding0 = 0;
                instance.padding1 = 0;
                instance.padding2 = 0;
                instances[firstInstance + written] = instance;
                ++written;
            }
        }
    }
}
