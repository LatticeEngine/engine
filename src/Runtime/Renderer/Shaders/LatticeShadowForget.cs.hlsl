// Marks the pages kept that something changed in: they are drawn again (ADR-0024, section 7).
#include "ShadowGiving.hlsli"
#include "ShadowObjects.hlsli"

struct Change
{
    float3 boxMin;      // where an object was, or is, in the world
    float  radius;
    float3 boxMax;
    uint   padding;
};
StructuredBuffer<Change>           changes : register(t0);
StructuredBuffer<LatticeShadowMap> maps    : register(t1);
RWStructuredBuffer<uint>           table   : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= changeCount || id.y >= mapCount)
        return;
    const Change change = changes[id.x];
    const LatticeShadowMap map = maps[id.y];
    float2 low;
    float2 high;
    if (map.previousFirstPage == LATTICE_NO_PREVIOUS_MAP || !rectangleAround(map, change.boxMin, change.boxMax, low, high))
        return;
    const float4 center = float4((change.boxMin + change.boxMax) * 0.5, 1.0);
    const float radius = safeRadius(center.xyz, change.radius);

    for (uint level = 0; level < map.levelCount; ++level)
    {
        const uint side = latticePagesAt(map, level);
        const uint2 first = min(uint2(low * side), side - 1);
        const uint2 last = min(uint2(high * side), side - 1);
        uint2 page;
        for (page.y = first.y; page.y <= last.y; ++page.y)
        {
            for (page.x = first.x; page.x <= last.x; ++page.x)
            {
                const uint index = latticePageIndex(map, level, page);
                if ((table[index] & (LATTICE_PAGE_GIVEN | LATTICE_PAGE_TO_DRAW)) != LATTICE_PAGE_GIVEN)
                    continue;
                float4 x;
                float4 y;
                pageRows(map, side, page, x, y);
                if (reaches(x, y, map.viewProjection[3], center, radius))
                    InterlockedOr(table[index], LATTICE_PAGE_TO_DRAW);
            }
        }
    }
}
