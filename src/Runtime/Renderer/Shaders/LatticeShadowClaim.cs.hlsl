// Chooses the precision of the frame: the first one whose pages fit in the pool. Then each page that kept its place says so to
// this place. One that must be drawn again, but that is not needed, loses it (ADR-0024, sections 5 and 7).
#include "ShadowGiving.hlsli"

RWStructuredBuffer<uint>  table    : register(u0);
RWStructuredBuffer<uint>  counters : register(u1);
RWStructuredBuffer<Place> places   : register(u2);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= pageCount)
        return;
    const uint placeCount = poolPages * poolPages;
    // Always as many turns: some versions of WARP, the software GPU of Windows, do one too many in a loop that stops when it
    // has found.
    uint coarser = 0;
    bool fits = false;
    for (uint i = 0; i < kMaxCoarser; ++i)
    {
        fits = fits || counters[kNeeded + i] <= placeCount;
        coarser += fits ? 0 : 1;
    }
    if (id.x == 0)
    {
        counters[kCoarser] = coarser;
        counters[kUsed] = min(counters[kNeeded + coarser], placeCount);
    }

    const uint entry = table[id.x];
    const bool isNeeded = (entry & (1u << (kNeededShift + coarser))) != 0;
    const bool isToDraw = (entry & LATTICE_PAGE_TO_DRAW) != 0;
    if ((entry & LATTICE_PAGE_GIVEN) == 0 || (isToDraw && !isNeeded))
    {
        // From now on, ASKED is for a page that needs a place.
        if (entry != 0)
            table[id.x] = isNeeded ? LATTICE_PAGE_ASKED : 0;
        if (isNeeded && isCoarsest(id.x))
            InterlockedAdd(counters[kUrgent], 1);
        return;
    }
    Place place = places[placeIndex(entry)];
    place.page = id.x;
    place.keptFrame = frame;
    if (isNeeded)
        place.askedFrame = frame;
    if (isToDraw)
        place.drawnFrame = frame;
    places[placeIndex(entry)] = place;
    table[id.x] = entry & (LATTICE_PAGE_GIVEN | LATTICE_PAGE_TO_DRAW | 0xFFFF);
}
