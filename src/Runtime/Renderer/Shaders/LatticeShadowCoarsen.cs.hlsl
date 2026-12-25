// Finds the pages that would be needed if everything was 1 to 4 levels coarser, and counts those of each precision (ADR-0024,
// section 5). A page covers 2 x 2 pages of the level before: no pixel has to ask again.
#include "ShadowGiving.hlsli"

StructuredBuffer<LatticeShadowMap> maps     : register(t0);
RWStructuredBuffer<uint>           table    : register(u0);
RWStructuredBuffer<uint>           counters : register(u1);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= pageCount || (table[id.x] & LATTICE_PAGE_ASKED) == 0)
        return;
    uint mapIndex = mapOf(id.x);
    const bool isSun = mapIndex < sunMapCount;
    LatticeShadowMap map = maps[mapIndex];
    uint level = 0;     // in the map: always 0 for a directional light, whose levels are maps
    uint inLevel = id.x - map.firstPage;
    uint side = map.pages;
    for (uint i = 1; i < map.levelCount; ++i)   // as in LatticeShadowClaim: always as many turns
    {
        if (inLevel >= side * side)
        {
            inLevel -= side * side;
            side >>= 1;
            ++level;
        }
    }
    int2 page = int2(inLevel % side, inLevel / side);

    uint index = id.x;
    for (uint coarser = 0; coarser <= kMaxCoarser; ++coarser)
    {
        // The first one that finds a page counts it. ASKED is never changed here: the others read it.
        const uint needed = 1u << (kNeededShift + coarser);
        uint before;
        InterlockedOr(table[index], needed, before);
        if ((before & needed) == 0)
            InterlockedAdd(counters[kNeeded + coarser], 1);
        if (isCoarsest(index))
            continue;       // it has no parent
        if (isSun)
        {
            // Two levels do not have the same centre: the page is found by its place in the world. >> rounds down, even
            // below 0.
            const int2 inWorld = int2(map.centerX - 32 + page.x, map.centerY + 31 - page.y) >> 1;
            map = maps[++mapIndex];
            page = clamp(int2(inWorld.x - map.centerX + 32, map.centerY + 31 - inWorld.y), 0, 63);
        }
        else
        {
            page >>= 1;
            ++level;
        }
        index = latticePageIndex(map, level, uint2(page));
    }
}
