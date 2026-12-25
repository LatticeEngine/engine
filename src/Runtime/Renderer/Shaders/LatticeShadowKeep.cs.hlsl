// Gives back to each page the place it had in the previous frame, whether a pixel asks for it or not (ADR-0024, section 7).
#include "ShadowGiving.hlsli"

StructuredBuffer<LatticeShadowMap> maps     : register(t0);
StructuredBuffer<uint>             previous : register(t1);     // the page table of the previous frame
RWStructuredBuffer<uint>           table    : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    const uint index = id.x;
    if (index >= pageCount)
        return;
    // What else is there was left by an older frame.
    uint entry = table[index] == LATTICE_PAGE_ASKED ? LATTICE_PAGE_ASKED : 0;

    const bool isSun = index < sunMapCount * kSunPages;
    const LatticeShadowMap map = maps[mapOf(index)];
    // If the stamp is not the one expected, the commands of the previous frame were never run.
    if (map.previousFirstPage != LATTICE_NO_PREVIOUS_MAP && previous[kStamp] == previousFrame)
    {
        uint inMap = index - map.firstPage;
        bool wasThere = true;
        if (isSun)
        {
            const int2 page = int2(inMap % map.pages, inMap / map.pages) + int2(map.shiftX, map.shiftY);
            wasThere = all(page >= 0) && all(page < int(map.pages));
            inMap = uint(page.y) * map.pages + uint(page.x);
        }
        if (wasThere)
            entry |= previous[map.previousFirstPage + inMap] & (LATTICE_PAGE_GIVEN | 0xFFFF);
    }
    table[index] = entry;
}
